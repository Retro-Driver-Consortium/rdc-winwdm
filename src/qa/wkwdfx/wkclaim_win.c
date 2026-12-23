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
#include "../../include/wkwdflegacy_win.h"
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

/* The longest name part the volume at root ("C:\\") takes; 0 when it cannot
 * be read. The host test puts its own here. */
static DWORD volume_name_limit(const char *root)
{
    DWORD limit = 0;

    return GetVolumeInformationA(root, NULL, 0, NULL, &limit, NULL, NULL, 0) ? limit : 0;
}

static DWORD (*name_limit)(const char *) = volume_name_limit;

/* Whether a rename changes a file's index on the volume of path: 1 on FAT,
 * whose index is the directory entry's place, 0 elsewhere, -1 when the
 * volume cannot be read. The host test puts its own here. */
static int volume_is_fat(const char *path)
{
    char root[WKCLAIM_PATH], name[16];

    if (!WkwdfxVolumeRoot(root, sizeof(root), path) ||
        !GetVolumeInformationA(root, NULL, 0, NULL, NULL, NULL, name, sizeof(name)))
        return -1;
    return !strncmp(name, "FAT", 3);
}

static int (*index_moves)(const char *) = volume_is_fat;

/* Whether nothing is at path, from the error of its lookup. An earlier
 * release's long staged name cannot exist on a volume of 8.3 names (NT
 * 3.1's FAT), which answers it with an invalid name: absent there, once the
 * volume says that it takes no long name. Any other error is a failure. */
static int absent_at(const char *path, DWORD error)
{
    char root[WKCLAIM_PATH];
    DWORD limit;

    if (missing(error))
        return 1;
    if ((error != ERROR_INVALID_NAME && error != ERROR_FILENAME_EXCED_RANGE) ||
        WkwdfxShortPath(path) || !WkwdfxVolumeRoot(root, sizeof(root), path))
        return 0;
    limit = name_limit(root);
    return limit && limit <= 12;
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
        return absent_at(path, error) ? WKCLAIM_ABSENT : busy(error) ? WKCLAIM_LOCKED : WKCLAIM_FAILED;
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
        return absent_at(path, error) ? WKCLAIM_ABSENT : busy(error) ? WKCLAIM_LOCKED : WKCLAIM_FAILED;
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

/* NtSetInformationFile for the deletion; the host test puts its own here. */
static SetInformationFn delete_set;

/* Mark the open file for deletion, so that the file deleted is the file
 * verified; it goes when the handle is closed. */
static LONG delete_status(HANDLE file)
{
    HMODULE ntdll = delete_set ? NULL : GetModuleHandleA("ntdll.dll");
    SetInformationFn set = delete_set ? delete_set
                           : ntdll ? (SetInformationFn)GetProcAddress(ntdll, "NtSetInformationFile")
                           : NULL;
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
        if (folder == INVALID_HANDLE_VALUE) {
            error = GetLastError();
            unpin(pinned);
            return absent_at(walk, error) ? PIN_MISSING : PIN_FAILED;
        }
        walk[i] = '\\';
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

/* Every registry commit of the helper. */
static LONG own_commit_system(HKEY key);

static int put_claim(HKEY key, const char *name, const WkclaimRecord *record)
{
    unsigned char data[WKCLAIM_SIZE];

    WkclaimEncode(record, data);
    return RegSetValueExA(key, name, 0, REG_BINARY, data, sizeof(data)) == ERROR_SUCCESS &&
           own_commit_system(key) == ERROR_SUCCESS;
}

/* The new file a publication fills beside its target, in the kit folder
 * (the claims never name a file outside it), has the 8.3 staged name of
 * WkclaimStagedPath; an earlier release's long form is read only. */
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
    char root[WKCLAIM_PATH], staged[WKCLAIM_PATH], earlier[WKCLAIM_PATH], full[WKCLAIM_PATH];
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
        !WkclaimStagedPath(staged, target, WKCLAIM_STAGED_FILE)) {
        printf("The claim name or a path is not valid.\n");
        return WKWDFX_USAGE;
    }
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
    /* A file an earlier release left at its long staged name is never taken
     * over either. */
    if (WkclaimStagedPath(earlier, target, WKCLAIM_EARLIER_FILE) &&
        (GetFileAttributesA(earlier) != INVALID_FILE_ATTRIBUTES || !absent_at(earlier, GetLastError()))) {
        printf("Could not make %s: a file of that name is there (one left by an interrupted "
               "Setup is never taken over: check it and delete it by hand).\n", earlier);
        unpin(&to);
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

static void ambiguous_kept(const char *path)
{
    printf("Kept: %s (Setup's bytes under another file identity, as a publication "
           "interrupted on a FAT drive leaves it); check it and delete it by hand.\n", path);
}

/* One path of a claim: returns the verdict acted upon; *refused is set
 * when a folder above the path is a reparse point. Only the file goes:
 * no folder is removed for a claim. look: the file is judged, not deleted,
 * and only what keeps it from being judged is reported. The caller reports
 * WKCLAIM_AMBIGUOUS. */
static enum WkclaimVerdict settle(const WkclaimRecord *record, const char *path, int look,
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
    seen = examine(path, look ? GENERIC_READ : GENERIC_READ | DELETE, &file, &id, &attrs);
    if (file != INVALID_HANDLE_VALUE) {
        if (on_step && !look)
            on_step(STEP_OPENED);
        read = digest_handle(file, digest);
    }
    verdict = WkclaimJudge(record, seen, &id, attrs, read ? digest : NULL);
    if (look && verdict != WKCLAIM_RETRY) {
        ;
    } else if (verdict == WKCLAIM_DELETE && !delete_open(file)) {
        printf("Kept: %s (verified as Setup's file, but it could not be deleted); its claim is "
               "kept for another removal.\n", path);
        verdict = WKCLAIM_RETRY;
    } else if (verdict == WKCLAIM_DELETE) {
        printf("Removed %s.\n", path);
    } else if (verdict == WKCLAIM_FOREIGN) {
        printf("Left in place: %s (not the file Setup placed).\n", path);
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

/* Record 0101, amendment for NT 3.1 to 3.51, "Flushes": a removal or
 * retirement of the own KMDF keeps its claims until the volume holding the
 * deletions has been flushed, so that a file a reset brings back is still
 * claimed by the next retry. NULL: the claims go as each file is settled. */
static int own_flush_volume(const char *root);

/* keep: the service files left (1 the owner, 2 the publisher), and this. */
#define KEEP_STAGED_NAMES 4u
static int cleanup_claims_flushed(const char *root_in, unsigned keep, const char *boot,
                                  const char *others, const char *flush_root,
                                  WkwdfxWinStep on_step);

static int cleanup_claims(const char *root_in, unsigned keep, const char *boot,
                          WkwdfxWinStep on_step)
{
    return cleanup_claims_flushed(root_in, keep, boot, NULL, NULL, on_step);
}

static int cleanup_claims_flushed(const char *root_in, unsigned keep, const char *boot,
                                  const char *others, const char *flush_root,
                                  WkwdfxWinStep on_step)
{
    char root[WKCLAIM_PATH], probe[WKCLAIM_PATH + 2];
    char names[CLAIM_MAX][WKCLAIM_NAME];
    unsigned char data[WKCLAIM_SIZE + 1];
    unsigned char drop[CLAIM_MAX];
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
    memset(drop, 0, sizeof(drop));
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
        } else if (others && WkclaimUnder(record.target, others)) {
            /* Not opened: the claimed file went with its folder. */
            if (GetFileAttributesA(others) != INVALID_FILE_ATTRIBUTES)
                printf("Left in place: %s (its folder is not the one Setup made).\n", record.target);
        } else {
            int refused_target = 0, refused_staged = 0;
            enum WkclaimVerdict a = WKCLAIM_GONE, s = WKCLAIM_GONE;

            /* The staged file itself is there: it was never renamed, and
             * whatever is at the final name is another's. The claim says so
             * before the file goes, for a retry that finds it gone. */
            if (record.state == WKCLAIM_STAGED) {
                s = settle(&record, record.staged, 1, on_step, &refused_staged);
                if (s == WKCLAIM_RETRY || refused_staged) {
                    retry = 1;
                    continue;
                }
                if (s == WKCLAIM_DELETE) {
                    record.state = WKCLAIM_WITHDRAWN;
                    if (!put_claim(key, names[i], &record)) {
                        failed = 1;
                        continue;
                    }
                }
            } else if (record.state == WKCLAIM_WITHDRAWN && own_commit_system(key) != ERROR_SUCCESS) {
                /* Seen in memory; an earlier flush of it can have failed. */
                failed = 1;
                continue;
            }
            if (record.state != WKCLAIM_WITHDRAWN)
                a = settle(&record, record.target, 0, on_step, &refused_target);
            else if (GetFileAttributesA(record.target) != INVALID_FILE_ATTRIBUTES)
                printf("Left in place: %s (not the file Setup placed).\n", record.target);
            s = WKCLAIM_GONE;
            if (record.state != WKCLAIM_PUBLISHED || !(keep & KEEP_STAGED_NAMES))
                s = settle(&record, record.staged, 0, on_step, &refused_staged);
            /* An own build's, where a rename keeps the index: another's. */
            if (a == WKCLAIM_AMBIGUOUS && flush_root && !index_moves(record.target)) {
                a = WKCLAIM_FOREIGN;
                printf("Left in place: %s (not the file Setup placed).\n", record.target);
            }
            if (a == WKCLAIM_AMBIGUOUS)
                ambiguous_kept(record.target);
            if (s == WKCLAIM_AMBIGUOUS)
                ambiguous_kept(record.staged);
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
        drop[i] = 1;
        if (!flush_root && RegDeleteValueA(key, names[i]) != ERROR_SUCCESS)
            failed = 1;
    }
    /* The deletions reach the disk before their claims go. */
    if (flush_root && !failed) {
        if (!own_flush_volume(flush_root)) {
            failed = 1;
        } else {
            for (i = 0; i < count; ++i)
                if (drop[i] && RegDeleteValueA(key, names[i]) != ERROR_SUCCESS)
                    failed = 1;
        }
    }
    if (own_commit_system(key) != ERROR_SUCCESS)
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
    /* NOACL and OPEN are confirmed answers; a read that failed is
     * UNCHECKED (record 0101, amendment for NT 3.1 to 3.51). */
    if (!claim_noacl && !GetVolumeInformationA(root, NULL, 0, NULL, NULL, &flags, NULL, 0)) {
        printf("Could not read the file system of %s (error %lu).\n", root, GetLastError());
        return WKWDFX_TRUST_UNCHECKED;
    }
    if (claim_noacl || !(flags & FS_PERSISTENT_ACLS)) {
        printf("%s keeps no access rights (a FAT drive, for example): any user may change the kit.\n",
               root);
        return WKWDFX_TRUST_NOACL;
    }
    if (!trusted_open(&t)) {
        trusted_close(&t);
        printf("Could not read the identity of this program's user.\n");
        return WKWDFX_TRUST_UNCHECKED;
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
                rc = WKWDFX_TRUST_UNCHECKED;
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
            rc = open < 0 ? WKWDFX_TRUST_UNCHECKED : WKWDFX_TRUST_OPEN;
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

/* set_route records the Route WKWDFX wrote, so that rollback and removal
 * delete only that value, unchanged (record 0101, amendment for NT 3.1 to
 * 3.51, "The route WKWDFX writes"). Zero: Route was there before. */
#define OWN_ROUTE_SET_OWN 1
#define OWN_ROUTE_SET_MICROSOFT 2
/* On NT 3.1 to 4.0 a Route WKWDFX writes goes with RouteSetBy = wkwdfx,
 * which the boot publisher deletes before it promotes any PendingRoute, so
 * that a selection the route command made is the user's. */
#define OWN_ROUTE_SET_BY "RouteSetBy"
#define OWN_ROUTE_SET_BY_WKWDFX "wkwdfx"
#define OWN_ROUTE_OWNED(r) ((r)->set_route && WkwdfxOwnLegacyScope(GetVersion()))
/* The values own_values gives for the Route this install wrote. */
#define OWN_ROUTE_VALUES(r) ((r)->set_route ? 1u + !!OWN_ROUTE_OWNED(r) : 0u)
/* The fresh install's order on NT 3.1 to 4.0 (same amendment): the build
 * complete and flushed, the volume flushed, the journal marked NAMED (an
 * ActiveBuild naming the build may follow), ActiveBuild, the journal marked
 * DECIDED with set_route, RouteSetBy, Route. ORDERED says the record keeps
 * this order; a record without it (an earlier build's) is taken as named
 * and decided. The bits lie above the key bits of new_keys, which an
 * earlier WKWDFX refuses as invalid data rather than misreading them. */
#define OWN_ORDERED 0x80000000UL
#define OWN_NAMED 0x40000000UL
#define OWN_DECIDED 0x20000000UL
#define OWN_FLAGS (OWN_ORDERED | OWN_NAMED | OWN_DECIDED)
/* Same amendment, "Records, upgrade and recovery": the first record stays
 * after its build retires (it owns the shared registration); RETIRED says
 * that build's retirement finished, its record of retirement cleared. */
#define OWN_RETIRED 0x10000000UL
/* Same amendment, "Flushes". SHORT, in a record from its first writing:
 * this release staged the build, at 8.3 names only; a record without it is
 * an earlier release's, whose folder and files can be at the long staged
 * names. FILLING, from the first writing until the images' volume flush
 * succeeded: only then can a file at a staged name be an unfinished one.
 * SWEPT, of a build being undone or retired: the staged names were cleared
 * of what was the build's with no claim of its own, and that is durable;
 * from then on a staged name is the build's only by a claim still staged.
 * MAKING: the folder (a bit each) is about to be made, its name free when
 * the bit was flushed; the made flag and the identity take its place. */
#define OWN_SHORT 0x08000000UL
#define OWN_FILLING 0x04000000UL
#define OWN_SWEPT 0x02000000UL
#define OWN_MAKING_KMDF 0x00800000UL
#define OWN_MAKING_BUILD 0x00400000UL
#define OWN_MAKING_OWNER 0x00200000UL
#define OWN_STAGING_FLAGS (OWN_SHORT | OWN_FILLING | OWN_SWEPT | OWN_MAKING_KMDF | OWN_MAKING_BUILD | OWN_MAKING_OWNER)
#define OWN_IS_NAMED(r) (!((r)->new_keys & OWN_ORDERED) || ((r)->new_keys & OWN_NAMED))
#define OWN_IS_DECIDED(r) (!((r)->new_keys & OWN_ORDERED) || ((r)->new_keys & OWN_DECIDED))
#define OWN_LEGACY() WkwdfxOwnLegacyScope(GetVersion())
/* Steps of the ordered install, the removal and the upgrade's volume flush
 * (the guest harness and the host test stop at them). */
#define STEP_VOLUME 180
#define STEP_NAMED 181
#define STEP_ACTIVE 182
#define STEP_DECIDED 183
#define STEP_MARKER 184
#define STEP_ROUTE 185
#define STEP_DIR_MADE 186
#define STEP_STAGED_VOLUME 187
#define STEP_UPGRADE_VOLUME 188
#define STEP_DETACHING 189
#define STEP_DETACHED 190
#define STEP_RETIRED 191
/* A build's retirement: its record written, its registration deleted, its
 * files and folder deleted, the volume and the registry flushed. */
#define STEP_RETIRE_RECORDED 192
#define STEP_RETIRE_UNREGISTERED 193
#define STEP_RETIRE_DELETED 194
#define STEP_RETIRE_FLUSHED 195
#define STEP_RETIRE_SWEPT 197
/* The journal says that a folder is about to be made. */
#define STEP_DIR_INTENT 196

/* A build's record of retirement: REG_SZ naming the build in its slot's
 * journal key, written and flushed before anything of the build is
 * deleted, cleared once its files and folder are deleted, the volume
 * flushed after those deletions, and its registration deleted and
 * flushed. Status and the guard read it. */
#define OWN_RETIRING "Retiring"
/* WDMHOST on NT 3.x that skipped publication because the route control key
 * was absent says so in its own volatile key, a sibling of it. */
#define OWN_HOST_MARKER "SYSTEM\\CurrentControlSet\\Control\\WkWdfHost"
#define OWN_HOST_UNCONFIGURED "unconfigured"
/* WDMHOST's published decision for the running boot that a failed check of
 * the processors makes (question 1690): no install then, a removal still. */
#define OWN_HOST_NO_PROCESSORS "refused processors"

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
        rc = own_commit_system(key);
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
            rc = own_commit_system(key);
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
    if (OWN_ROUTE_OWNED(r))
        own_value(v++, OWN_CONTROL, OWN_ROUTE_SET_BY, REG_SZ, 0, OWN_ROUTE_SET_BY_WKWDFX);
    if (r->set_route)
        own_value(v++, OWN_CONTROL, "Route", REG_SZ, 0,
                  r->set_route == OWN_ROUTE_SET_MICROSOFT ? "microsoft" : "own");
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

/* Whether a staged name can hold something of the build's that no claim
 * still staged names: until its images' volume flush, or, for an earlier
 * release's build, which does not tell, until an undo swept them. */
#define OWN_STAGED_NAMES(r) (!((r)->new_keys & OWN_SWEPT) && (!((r)->new_keys & OWN_SHORT) || ((r)->new_keys & OWN_FILLING)))

enum OwnFolder { OWN_FOLDER_OURS, OWN_FOLDER_OTHERS, OWN_FOLDER_ABSENT, OWN_FOLDER_UNREADABLE };
static enum OwnFolder own_folder_at(const char *path, const WkclaimIdentity *expected, HANDLE *hold);

/* The claims of a build being undone, with its folder held while they are
 * judged, so that it stays the one it is: in another's folder none of its
 * files is opened. */
static int own_cleanup(const OwnRecord *r, const char *directory, unsigned keep, const char *boot,
                       WkwdfxWinStep on_step)
{
    HANDLE folder = INVALID_HANDLE_VALUE;
    enum OwnFolder is = r->made_build ? own_folder_at(directory, &r->build_id, &folder) : OWN_FOLDER_OURS;
    int rc = WKWDFX_WRITE;

    if (is != OWN_FOLDER_UNREADABLE)
        rc = cleanup_claims_flushed(r->root, keep, boot, is == OWN_FOLDER_OURS ? NULL : directory, OWN_LEGACY() ? r->root : NULL, on_step);
    else
        printf("Could not read the KMDF build folder %s; its files are left for another run.\n", directory);
    if (folder != INVALID_HANDLE_VALUE)
        CloseHandle(folder);
    return rc;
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
        if (!OWN_STAGED_NAMES(r))
            keep |= KEEP_STAGED_NAMES;
        rc = own_cleanup(r, directory, keep, boot, on_step);
    } else {
        /* Into the folder the journal records, held until all are placed. */
        HANDLE hold = INVALID_HANDLE_VALUE;

        if (r->made_build && own_folder_at(directory, &r->build_id, &hold) != OWN_FOLDER_OURS) {
            printf("The KMDF build folder %s is not the one just made.\n", directory);
            rc = WKWDFX_WRITE;
        }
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
        if (hold != INVALID_HANDLE_VALUE)
            CloseHandle(hold);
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
           own_commit_system(key) == ERROR_SUCCESS;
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
    if (!memchr(record->root, 0, sizeof(record->root)) || record->set_route > OWN_ROUTE_SET_MICROSOFT ||
        record->made_kmdf > 1 || record->made_build > 1 ||
        record->made_owner_dir > 1 ||
        (record->made_owner_dir && record->manifest.machine != 0x8664) ||
        (record->manifest.machine == 0x8664 &&
         (!record->owner ||
          (record->extra_sizes[0] != WKWDFX_OWN_AMD64_MANIFEST_SIZE &&
           record->extra_sizes[0] != WKWDFX_OWN_MANIFEST_SIZE) ||
          !record->extra_sizes[1] || record->extra_sizes[1] > WKWDFX_MAX_DRIVER_SIZE ||
          !record->extra_sizes[2] || record->extra_sizes[2] > WKWDFX_MAX_DRIVER_SIZE)) ||
        (record->new_keys & ~(((1UL << OWN_KEY_COUNT) - 1) | OWN_FLAGS | OWN_RETIRED | OWN_STAGING_FLAGS)) ||
        ((record->new_keys & (OWN_NAMED | OWN_DECIDED)) && !(record->new_keys & OWN_ORDERED)) ||
        ((record->new_keys & OWN_ORDERED) && (record->owner || record->version != 2)))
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
           own_commit_system(key) == ERROR_SUCCESS;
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

/* NtCreateFile (NT DDK) makes the directory and returns its handle with
 * DELETE access, so that a failure before its identity is recorded can
 * discard precisely the new directory (own_make_dir). */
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

/* The long name an earlier release made a folder at (<folder>.WKNEW),
 * which is read only. */
static int own_stage_directory(char *staged, const char *target)
{
    return WkclaimStagedPath(staged, target, WKCLAIM_EARLIER_FOLDER);
}

/* A folder is made at its own name, never renamed: on FAT a rename changes
 * a folder's file index, and a reset can take it back. The journal says
 * first that it is about to be made (making), its name being free; then the
 * folder's identity. Cut between the two, a folder there is this install's
 * and empty. A name taken meanwhile is somebody else's: the intent goes. */
static int own_make_dir(const char *target, HKEY key, OwnRecord *record, DWORD making,
                        DWORD *made, WkclaimIdentity *identity, WkwdfxWinStep on_step)
{
    char ntname[WKCLAIM_PATH + sizeof("\\DosDevices\\")];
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

    if (!create || strlen(target) >= WKCLAIM_PATH)
        return 0;
    sprintf(ntname, "%s%s", WkwdfxNtDosPrefix(GetVersion()), target);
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
    record->new_keys |= making;
    if (!own_record_put(key, record)) {
        printf("Could not write or flush the own KMDF directory intent for %s.\n", target);
        return 0;
    }
    if (on_step)
        on_step(STEP_DIR_INTENT);
    status = create(&file, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | DELETE | SYNCHRONIZE,
               &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
               2, 0x21, NULL, 0); /* FILE_CREATE, DIRECTORY_FILE | SYNCHRONOUS_IO_NONALERT */
    if (status < 0) {
        printf("NtCreateFile could not create the own KMDF directory %s (status 0x%08lx).\n",
               target, (unsigned long)status);
        record->new_keys &= ~making;
        (void)own_record_put(key, record);
        return 0;
    }
    ok = examine_handle(file, identity, &attrs) && WkwdfxPlainDirectory(attrs);
    if (ok && on_step)
        on_step(STEP_DIR_MADE); /* made, not yet recorded: a reset leaves it unclaimed */
    if (ok) {
        *made = 1;
        record->new_keys &= ~making;
        ok = own_record_put(key, record);
        if (!ok)
            printf("Could not write or flush the own KMDF directory claim for %s.\n", target);
    }
    if (!ok)
        discard_new(file, target);
    CloseHandle(file);
    return ok;
}

typedef LONG (WINAPI *QueryInformationFn)(HANDLE, IoStatus *, void *, ULONG, int);

/* Whether the open folder, or file, has named streams: 0 none (FAT and HPFS
 * have none), 1 some, -1 when the system does not say.
 * NtQueryInformationFile, the class FileStreamInformation (NT DDK): a file
 * lists its data first. The host test puts its own here. */
static int named_streams(HANDLE file, const char *path, int is_file)
{
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    QueryInformationFn query = ntdll ? (QueryInformationFn)GetProcAddress(ntdll, "NtQueryInformationFile") : NULL;
    ULONG data[128];
    char root[WKCLAIM_PATH], name[16];
    IoStatus io;
    LONG status;

    if (WkwdfxVolumeRoot(root, sizeof(root), path) &&
        GetVolumeInformationA(root, NULL, 0, NULL, NULL, NULL, name, sizeof(name)) &&
        (!strncmp(name, "FAT", 3) || !strcmp(name, "HPFS")))
        return 0;
    memset(&io, 0, sizeof(io));
    memset(data, 0, sizeof(data));
    status = query ? query(file, &io, data, sizeof(data), 22) : (LONG)0xC0000001UL;
    if (status == (LONG)0x80000005UL) /* STATUS_BUFFER_OVERFLOW */
        return 1;
    return status < 0 ? -1 : is_file ? data[0] != 0 : io.information != 0;
}

static int (*own_streams)(HANDLE, const char *, int) = named_streams;

/* What stands at path for the folder with this identity: OURS, OTHERS,
 * ABSENT or UNREADABLE now (an undo then waits). hold: when given, takes
 * the handle, which keeps the folder at its name until it is closed; only
 * OURS needs that. One that cannot be listed is told by its attributes. */
static enum OwnFolder own_folder_at(const char *path, const WkclaimIdentity *expected, HANDLE *hold)
{
    static const DWORD access[] = { FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_READ_ATTRIBUTES };
    WkclaimIdentity id;
    DWORD attrs;
    enum OwnFolder is = OWN_FOLDER_UNREADABLE;
    unsigned i;

    if (hold)
        *hold = INVALID_HANDLE_VALUE;
    for (i = 0; is == OWN_FOLDER_UNREADABLE && i < 2; ++i) {
        HANDLE file = CreateFileA(path, access[i], FILE_SHARE_READ | FILE_SHARE_WRITE | (i ? FILE_SHARE_DELETE : 0),
                                  NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | (nt5() ? OPEN_REPARSE_POINT : 0),
                                  NULL);

        if (file == INVALID_HANDLE_VALUE) {
            if (absent_at(path, GetLastError()))
                return OWN_FOLDER_ABSENT;
            continue;
        }
        if (examine_handle(file, &id, &attrs))
            is = !WkclaimSameDirectory(expected, &id, attrs) ? OWN_FOLDER_OTHERS :
                 i ? OWN_FOLDER_UNREADABLE : OWN_FOLDER_OURS;
        if (hold && is == OWN_FOLDER_OURS)
            *hold = file;
        else
            CloseHandle(file);
    }
    return is;
}

/* Remove the folder at path when it is the one claimed and empty. One that
 * is positively another's, or holds something, is left: nothing of the
 * claim's is there. 0 when it could not be read or removed now, or when
 * it can be the claim's under another index: an earlier release renamed its
 * folders, which on FAT changes that. */
static int own_drop_dir(const char *path, const WkclaimIdentity *expected, int earlier)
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
    /* Another's may not be open to deletion; it need not be. */
    if (!(earlier && index_moves(path)) && own_folder_at(path, expected, NULL) == OWN_FOLDER_OTHERS) {
        printf("The KMDF directory %s is not the one claimed; it was left in place.\n", path);
        unpin(&pinned);
        return 1;
    }
    file = CreateFileA(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | DELETE,
                       FILE_SHARE_READ, NULL, OPEN_EXISTING, flags, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();

        ok = absent_at(path, error);
        if (!ok)
            printf("Could not open the claimed KMDF directory %s (error %lu).\n", path,
                   (unsigned long)error);
    } else if (!examine_handle(file, &seen, &attrs)) {
        printf("Could not read the identity of the claimed KMDF directory %s (error %lu).\n",
               path, (unsigned long)GetLastError());
        ok = 0;
        CloseHandle(file);
    } else {
        ok = 1;
        if (!WkclaimSameDirectory(expected, &seen, attrs) && earlier && WkwdfxPlainDirectory(attrs) &&
            index_moves(path)) {
            printf("The KMDF directory %s can be the one an interrupted install made; check it, delete it by "
                   "hand and retry.\n", path);
            ok = 0;
        } else if (!WkclaimSameDirectory(expected, &seen, attrs)) {
            printf("The KMDF directory %s is not the one claimed (attributes 0x%lx, volume "
                   "%08lx index %08lx:%08lx; claimed volume %08lx index %08lx:%08lx); it was "
                   "left in place.\n", path, (unsigned long)attrs, seen.volume,
                   seen.index_high, seen.index_low, expected->volume, expected->index_high,
                   expected->index_low);
        } else {
            int streams = own_streams(file, path, 0);
            LONG status = streams ? (LONG)0xC0000101UL : delete_status(file);

            /* STATUS_DIRECTORY_NOT_EMPTY (NT DDK ntstatus.h): keep foreign
             * contents, a named stream among them. */
            ok = streams >= 0 && (status >= 0 || status == (LONG)0xC0000101UL);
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

/* At its name and, for an earlier release's build, at its long staged one;
 * each is attempted, whatever the other did. */
static int own_drop_dirs(const char *target, const WkclaimIdentity *identity, const OwnRecord *r)
{
    char earlier[WKCLAIM_PATH];
    int earlier_release = !(r->new_keys & OWN_SHORT), ok = own_drop_dir(target, identity, earlier_release);

    if (earlier_release &&
        (!own_stage_directory(earlier, target) || !own_drop_dir(earlier, identity, earlier_release)))
        ok = 0;
    return ok;
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Flushes" (install, staging):
 * a reset can leave, at the names the journal reserved, a folder made
 * before its identity was recorded (at its own name, or at an earlier
 * release's <folder>.WKNEW) and, in the build folder the journal made, a
 * staged file filled before its claim (<stem>.KNW, or an earlier release's
 * <name>.KMDFNEW), whole or partial. An undo removes the folder while it
 * is empty, and the file through its handle while the folders above it are
 * held and the build folder is the one the journal claims. */
#define OWN_DIR_FLAGS (FILE_FLAG_BACKUP_SEMANTICS | (nt5() ? OPEN_REPARSE_POINT : 0))

static int own_file_absent(const char *path);

/* used: a folder with something in it, a named stream included, or anything
 * but a plain folder, is not this install's: it stays. */
static int own_drop_unclaimed_at(const char *staged, int used)
{
    Pinned pinned;
    HANDLE file;
    WkclaimIdentity seen;
    DWORD attrs;
    int pin, ok;

    pin = pin_folders(staged, &pinned);
    if (pin != PIN_OK)
        return pin == PIN_MISSING;
    file = CreateFileA(staged, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | DELETE, FILE_SHARE_READ,
                       NULL, OPEN_EXISTING, OWN_DIR_FLAGS, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        ok = absent_at(staged, GetLastError());
        if (!ok && used) {
            /* A file need not be open to deletion to be told from a folder. */
            file = CreateFileA(staged, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               NULL, OPEN_EXISTING, OWN_DIR_FLAGS, NULL);
            if (file != INVALID_HANDLE_VALUE) {
                ok = examine_handle(file, &seen, &attrs) && !WkwdfxPlainDirectory(attrs);
                CloseHandle(file);
            }
        }
    } else {
        LONG status = (LONG)0xC0000001UL;
        int seen_ok = examine_handle(file, &seen, &attrs), plain = seen_ok && WkwdfxPlainDirectory(attrs);
        int streams = plain ? own_streams(file, staged, 0) : 0;

        if (plain && !streams)
            status = delete_status(file);
        /* STATUS_DIRECTORY_NOT_EMPTY */
        ok = status >= 0 || (used && seen_ok && (!plain || streams > 0 || status == (LONG)0xC0000101UL));
        CloseHandle(file);
        if (status >= 0)
            printf("Removed %s, left by an interrupted install.\n", staged);
    }
    unpin(&pinned);
    if (!ok)
        printf("Could not remove %s, left by an interrupted install (only an empty folder is "
               "removed); check it, delete it by hand and retry.\n", staged);
    return ok;
}

/* A folder the record does not hold as made: one about to be made, or for
 * an earlier release's build one at its long staged name. */
static int own_drop_unclaimed_dir(const char *target, const OwnRecord *r, DWORD making)
{
    char earlier[WKCLAIM_PATH];

    if (r->new_keys & OWN_SHORT)
        return !(r->new_keys & making) || own_drop_unclaimed_at(target, 1);
    return own_stage_directory(earlier, target) && own_drop_unclaimed_at(earlier, 0);
}

/* Whether file i of the build lies in its build folder (the first build's
 * owner image and every publisher image live elsewhere). */
static int own_in_build_folder(unsigned slot, unsigned i)
{
    return i != WKWDFX_OWN_PUBLISHER && (slot || i != WKWDFX_OWN_OWNER);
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

/* The Route this install wrote goes only while it is unchanged; a value
 * changed since is the user's and stays. */
static int own_drop_written(const OwnValue *value)
{
    LONG rc = own_compare(value);

    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_ALREADY_EXISTS || rc == ERROR_MORE_DATA)
        return 1;
    return rc == ERROR_SUCCESS && own_drop(value);
}

/* A Microsoft Route goes only while RouteSetBy still says this install
 * wrote it; RouteSetBy goes after it, so an interrupted removal still finds
 * its owner. An own Route goes with the build it selects (own_route_value). */
static int own_drop_stale_marker(void);

static int own_drop_written_route(const OwnRecord *r)
{
    OwnValue written, owner;

    if (!r->set_route)
        return own_drop_stale_marker();
    own_value(&owner, OWN_CONTROL, OWN_ROUTE_SET_BY, REG_SZ, 0, OWN_ROUTE_SET_BY_WKWDFX);
    if (r->set_route == OWN_ROUTE_SET_MICROSOFT &&
        (!OWN_ROUTE_OWNED(r) || own_compare(&owner) == ERROR_SUCCESS)) {
        own_value(&written, OWN_CONTROL, "Route", REG_SZ, 0, "microsoft");
        if (!own_drop_written(&written))
            return 0;
    }
    return !OWN_ROUTE_OWNED(r) || own_drop_written(&owner);
}

/* These keys share the SYSTEM hive. Flush it even when a preceding
 * attempt already deleted the value in memory. */
static int own_flush(const char *path)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);

    if (rc == ERROR_SUCCESS) {
        rc = own_commit_system(key);
        RegCloseKey(key);
    }
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

static LONG own_read_string(const char *key, const char *name, char *text, DWORD capacity);

/* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes": a
 * journal that says WKWDFX is writing a route (DECIDED with set_route) is
 * resolved by what the retry or rollback finds. */
enum {
    OWN_ROUTE_DONE,         /* the value written, another route, or nothing owned */
    OWN_ROUTE_DECIDE,       /* ActiveBuild written, the route not yet decided */
    OWN_ROUTE_WRITE,        /* RouteSetBy, no Route, no PendingRoute: write Route */
    OWN_ROUTE_MARKER_FIRST, /* no RouteSetBy, Route or PendingRoute: WKWDFX's own cut write */
    OWN_ROUTE_GIVE_WAY      /* RouteSetBy, no Route, a PendingRoute: delete RouteSetBy */
};

static LONG own_text_state(const char *name, char *text, DWORD capacity)
{
    LONG rc = own_read_string(OWN_CONTROL, name, text, capacity);

    /* A value too long or of another type is present all the same. */
    return rc == ERROR_INVALID_DATA || rc == ERROR_MORE_DATA ? ERROR_SUCCESS : rc;
}

static void own_route_values(const OwnRecord *r, OwnValue *owner, OwnValue *written)
{
    own_value(owner, OWN_CONTROL, OWN_ROUTE_SET_BY, REG_SZ, 0, OWN_ROUTE_SET_BY_WKWDFX);
    own_value(written, OWN_CONTROL, "Route", REG_SZ, 0,
              r->set_route == OWN_ROUTE_SET_MICROSOFT ? "microsoft" : "own");
}

/* The host test's seam between the route reads (a promotion attempted
 * there must find the guard holding it off). */
static void (*own_route_reads)(void);

/* -1 when a value cannot be read. */
static int own_route_progress(const OwnRecord *r)
{
    OwnValue owner, written;
    char text[16];
    LONG marker, route, pending;

    if ((r->new_keys & OWN_ORDERED) && !(r->new_keys & OWN_DECIDED))
        return OWN_ROUTE_DECIDE;
    if (!r->set_route || !(r->new_keys & OWN_ORDERED))
        return OWN_ROUTE_DONE;
    own_route_values(r, &owner, &written);
    marker = own_compare(&owner);
    if (marker == ERROR_MORE_DATA)
        marker = ERROR_ALREADY_EXISTS; /* another value: not the marker */
    route = own_text_state("Route", text, sizeof(text));
    if (own_route_reads)
        own_route_reads();
    pending = own_text_state("PendingRoute", text, sizeof(text));
    if ((marker != ERROR_SUCCESS && marker != ERROR_FILE_NOT_FOUND && marker != ERROR_ALREADY_EXISTS) ||
        (route != ERROR_SUCCESS && route != ERROR_FILE_NOT_FOUND) ||
        (pending != ERROR_SUCCESS && pending != ERROR_FILE_NOT_FOUND))
        return -1;
    if (route == ERROR_SUCCESS)
        return OWN_ROUTE_DONE; /* the value written, or a route that stays selected */
    if (marker == ERROR_SUCCESS)
        return pending == ERROR_SUCCESS ? OWN_ROUTE_GIVE_WAY : OWN_ROUTE_WRITE;
    /* A promotion revokes the marker only while a PendingRoute exists and
     * leaves Route written or PendingRoute intact. */
    return marker == ERROR_FILE_NOT_FOUND && pending == ERROR_FILE_NOT_FOUND ?
           OWN_ROUTE_MARKER_FIRST : OWN_ROUTE_DONE;
}

/* Finish a decided route write; each step counts once its flush succeeded,
 * so the control key is flushed first (a value seen in memory may not have
 * reached the disk). */
static int own_finish_route(const OwnRecord *r, WkwdfxWinStep on_step)
{
    OwnValue owner, written;
    char route[16];
    int progress;

    if (!own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    progress = own_route_progress(r);
    own_route_values(r, &owner, &written);
    switch (progress) {
    case OWN_ROUTE_MARKER_FIRST:
        if (own_put(&owner) != 1)
            return WKWDFX_WRITE;
        if (on_step)
            on_step(STEP_MARKER);
        /* fall through: then the route */
    case OWN_ROUTE_WRITE:
        if (own_put(&written) != 1)
            return WKWDFX_WRITE;
        if (on_step)
            on_step(STEP_ROUTE);
        return WKWDFX_OK;
    case OWN_ROUTE_GIVE_WAY:
        if (!own_drop(&owner))
            return WKWDFX_WRITE;
        printf("A KMDF route change is pending; it stays and takes effect when Windows restarts.\n");
        return WKWDFX_OK;
    case OWN_ROUTE_DONE:
        if (r->set_route && own_compare(&written) != ERROR_SUCCESS &&
            own_read_string(OWN_CONTROL, "Route", route, sizeof(route)) == ERROR_SUCCESS)
            printf("The KMDF route stays %s.\n", route);
        return WKWDFX_OK;
    default:
        return WKWDFX_WRITE;
    }
}

/* Same amendment: a marker left without its route and without a journal
 * is stale; detach and any later helper run delete it. */
/* What a refusal says that changed nothing, but for that marker. */
static int own_marker_dropped;

static void own_nothing_changed(void)
{
    printf(own_marker_dropped ? "Nothing else was changed.\n" : "Nothing was changed.\n");
}

static int own_drop_stale_marker(void)
{
    OwnValue owner;
    char route[16];
    LONG rc;

    if (!OWN_LEGACY())
        return 1;
    own_value(&owner, OWN_CONTROL, OWN_ROUTE_SET_BY, REG_SZ, 0, OWN_ROUTE_SET_BY_WKWDFX);
    rc = own_compare(&owner);
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_ALREADY_EXISTS || rc == ERROR_MORE_DATA)
        return 1;
    if (rc != ERROR_SUCCESS || own_text_state("Route", route, sizeof(route)) != ERROR_FILE_NOT_FOUND)
        return rc == ERROR_SUCCESS;
    printf("Deleting a stale KMDF route marker (RouteSetBy) left without its route.\n");
    own_marker_dropped = 1;
    return own_drop(&owner);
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
    return own_commit_system(key) == ERROR_SUCCESS;
}

static int own_owner_key_result(void);

/* unselected: the rollback of a build no capture could select (record
 * 0101, amendment for NT 3.1 to 3.51, "Publication guard"): its own
 * artifacts and registration only, no route-wide value written. */
static int own_remove_first(const char *root, DWORD publisher_start, DWORD owner_start,
                            int unselected, WkwdfxWinStep on_step)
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
    status = unselected ? ERROR_FILE_NOT_FOUND : own_compare(&values[n - 1]);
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
    n -= 1 + OWN_ROUTE_VALUES(&r);
    for (i = 0; i < n; ++i) {
        LONG seen = own_compare(&values[i]);

        if (seen != ERROR_SUCCESS && seen != ERROR_FILE_NOT_FOUND) {
            printf("Own KMDF registry claim differs: %s under %s.\n", values[i].name, values[i].key);
            goto done;
        }
    }
    /* An own Route goes with the build it selects; a Microsoft one only
     * when this install wrote it and it is unchanged. */
    if ((status == ERROR_SUCCESS && !own_route_value(&pending, 0)) ||
        ((status == ERROR_SUCCESS || r.set_route == OWN_ROUTE_SET_OWN) &&
         !own_route_value(&route, 0)))
        goto done;
    rc = WKWDFX_WRITE;
    if (!unselected &&
        ((status == ERROR_SUCCESS && !own_route_value(&pending, 1)) ||
         ((status == ERROR_SUCCESS || r.set_route == OWN_ROUTE_SET_OWN) &&
          !own_route_value(&route, 1)) ||
         !own_drop_written_route(&r) ||
         !own_drop(&values[n + OWN_ROUTE_VALUES(&r)])))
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
    if ((!r.made_build && !own_drop_unclaimed_dir(folder, &r, OWN_MAKING_BUILD)) ||
        (!r.made_kmdf && !own_drop_unclaimed_dir(kmdf, &r, OWN_MAKING_KMDF))) {
        rc = WKWDFX_WRITE;
        goto done;
    }
    if (!r.made_owner_dir && (r.new_keys & OWN_MAKING_OWNER) &&
        (!own_owner_dir(owner, kmdf, r.manifest.machine) ||
         !own_drop_unclaimed_dir(owner, &r, OWN_MAKING_OWNER))) {
        rc = WKWDFX_WRITE;
        goto done;
    }
    if ((r.made_owner_dir &&
         (!own_owner_dir(owner, kmdf, r.manifest.machine) ||
          !own_drop_dirs(owner, &r.owner_dir_id, &r))) ||
        (r.made_build && !own_drop_dirs(folder, &r.build_id, &r)) ||
        (r.made_kmdf && !own_drop_dirs(kmdf, &r.kmdf_id, &r))) {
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
    /* The record and its folder claims stay until the deletions' volume
     * is flushed. */
    if (OWN_LEGACY() && !own_flush_volume(r.root))
        goto done;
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
    unsigned retiring;     /* the slots whose record of retirement stands */
    unsigned retired;      /* the slots whose record says that it was cleared */
    enum WkclaimBootPhase boot_phase;
    /* pending: PendingRoute absent (0), one the boot publisher promotes (1)
     * or a malformed one (-1); pending_route is the second. Unread (0)
     * outside the publication guard on NT 3.1 to 4.0. */
    int queued, pending, pending_route;
    WkclaimRecord service_claim[2];
} OwnState;

static int own_bytes_at(const char *path, unsigned long bytes, const unsigned char *digest,
                        int partial);
static int own_image_name(const OwnBuild *b, unsigned i, const char *target, int k, char *path);
/* k = 3 * folder + file (own_image_name); 0 is the final name. */
#define OWN_IMAGE_NAMES 6
#define OWN_STAGED_NAME(k) ((k) % 3 != 0)
/* Whether an image can stand at name k > 0 by its place alone: at the long
 * names only for an earlier release's build. */
#define OWN_NAME_USED(b, k) \
    (OWN_STAGED_NAMES(&(b)->record) && (!((b)->record.new_keys & OWN_SHORT) || (k) < 2))

/* What a published claim's final name holds, judged through one handle: 1
 * the image, 0 nothing or another's file, -1 what cannot be read now. */
static int own_final_is(const char *target, const WkclaimRecord *claim)
{
    WkclaimIdentity id;
    unsigned char digest[32];
    DWORD attrs;
    HANDLE file;
    enum WkclaimSeen seen = examine(target, GENERIC_READ, &file, &id, &attrs);
    int is = -1;

    if (seen == WKCLAIM_ABSENT)
        return 0;
    if (seen == WKCLAIM_OPENED) {
        if (file == INVALID_HANDLE_VALUE || memcmp(&id, &claim->id, sizeof(id)) ||
            (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            is = 0;
        else if (digest_handle(file, digest))
            is = !memcmp(digest, claim->digest, sizeof(digest));
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    return is;
}

/* Images at names no claim settles: the staged name of an image with no
 * claim (a fill cut before its claim, whole or partial), and both names in
 * the folder's staged name (a folder move a reset lost; the image itself,
 * or a part of it at its staged name there). The folders above the file are
 * held, its own among them, which is the one the journal claims; the file
 * is opened once, sharing nothing but reading, and judged and deleted
 * through that handle: the image's own bytes, or, at a staged name, a file
 * shorter than it. Such a part has no digest to check. It is taken by its
 * place: a name the journal reserved, in a folder this install made, while
 * the record says that its images are not all there yet. */
static int own_drop_unclaimed_files(const OwnBuild *b, unsigned slot, const char *kmdf)
{
    const OwnRecord *r = &b->record;
    HANDLE hold = INVALID_HANDLE_VALUE;
    HKEY key = NULL;
    unsigned i;
    enum OwnFolder is, early = OWN_FOLDER_ABSENT;
    HANDLE hold_long = INVALID_HANDLE_VALUE;
    char long_folder[WKCLAIM_PATH];
    int k, ok = 1, others;

    if (!r->made_build)
        return 1;
    /* Another's in the build folder's place, or none: nothing in it is the
     * build's. */
    is = own_folder_at(b->folder, &r->build_id, &hold);
    others = is != OWN_FOLDER_OURS;
    if (is == OWN_FOLDER_UNREADABLE)
        printf("Could not read the KMDF build folder %s; its files are left for another run.\n", b->folder);
    if (!(r->new_keys & OWN_SHORT)) {
        early = own_stage_directory(long_folder, b->folder) ?
                own_folder_at(long_folder, &r->build_id, &hold_long) : OWN_FOLDER_UNREADABLE;
        if (early == OWN_FOLDER_UNREADABLE)
            printf("Could not read the staged folder of %s; its files are left for another run.\n", b->folder);
    }
    if (is == OWN_FOLDER_UNREADABLE || early == OWN_FOLDER_UNREADABLE ||
        own_journal(slot, 1, 0, &key) != WKWDFX_OK) {
        if (hold != INVALID_HANDLE_VALUE)
            CloseHandle(hold);
        if (hold_long != INVALID_HANDLE_VALUE)
            CloseHandle(hold_long);
        return 0;
    }
    for (i = 0; ok && i < own_total(r); ++i) {
        char target[WKCLAIM_PATH], path[WKCLAIM_PATH], folder[WKCLAIM_PATH];
        DWORD type, size = 0, attrs;
        WkclaimIdentity id;
        Pinned pinned;
        HANDLE handle;
        enum WkclaimSeen seen;
        unsigned char digest[32];
        unsigned char data[WKCLAIM_SIZE];
        WkclaimRecord claim;
        LONG rc;
        int claimed, moved, final = 1;

        if (!own_in_build_folder(slot, i))
            continue;
        size = sizeof(data);
        rc = key ? RegQueryValueExA(key, own_files[i], NULL, &type, data, &size) : ERROR_FILE_NOT_FOUND;
        claimed = rc != ERROR_FILE_NOT_FOUND;
        if (!own_target(target, r, slot, i, kmdf, b->folder)) {
            ok = 0;
            break;
        }
        /* A published image not at its final name can be back at its staged
         * one, whole, by a rename a reset lost. Else a claimed image's names
         * in its own folder are the claim's. A final name that cannot be
         * read now tells neither. */
        if (rc == ERROR_SUCCESS && type == REG_BINARY && WkclaimDecode(&claim, data, size) &&
            claim.state == WKCLAIM_PUBLISHED && WkwdfxEqual(claim.target, target) &&
            !memcmp(claim.digest, own_hash(r, i), sizeof(claim.digest)) && !others)
            final = own_final_is(target, &claim);
        moved = !final;
        if (final < 0) {
            printf("Could not read %s, which an interrupted install claims.\n", target);
            ok = 0;
            break;
        }
        for (k = claimed && !moved ? 3 : 1; ok && k < OWN_IMAGE_NAMES; ++k) {
            if (!OWN_NAME_USED(b, k))
                continue;
            if (!own_image_name(b, i, target, k, path)) {
                ok = 0;
                break;
            }
            if ((others && k < 3) || (k >= 3 && early != OWN_FOLDER_OURS) || own_file_absent(path) || (moved && k < 3 && !WkwdfxEqual(path, claim.staged)))
                continue;
            if (k < 3)
                strcpy(folder, b->folder);
            else if (!own_stage_directory(folder, b->folder)) {
                ok = 0;
                break;
            }
            if (pin_folders(path, &pinned) != PIN_OK) {
                ok = 0;
                break;
            }
            handle = CreateFileA(folder, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, OWN_DIR_FLAGS, NULL);
            ok = handle != INVALID_HANDLE_VALUE && examine_handle(handle, &id, &attrs);
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
            /* In a folder that is not the one made nothing is the build's. */
            if (ok && WkclaimSameDirectory(&r->build_id, &id, attrs)) {
                /* Judged and deleted through one handle: the image, or with
                 * no claim a part of it; where a rename keeps the index a
                 * published image keeps its identity. */
                int whole, part, read = 1, moved_here = moved && k < 3, moves = 1, streams = 0;

                seen = examine(path, GENERIC_READ | DELETE, &handle, &id, &attrs);
                part = whole = seen == WKCLAIM_OPENED && handle != INVALID_HANDLE_VALUE &&
                               !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                               !id.size_high;
                part = part && !claimed && OWN_STAGED_NAME(k) && id.size_low < own_size(r, i);
                whole = whole && id.size_low == own_size(r, i);
                if (whole && moved_here && memcmp(&id, &claim.id, sizeof(id)))
                    moves = index_moves(path);
                if (whole && moves) {
                    read = digest_handle(handle, digest);
                    whole = read && !memcmp(digest, own_hash(r, i), sizeof(digest));
                }
                if (whole && moves <= 0) {
                    read = !moves; /* a volume that cannot be read tells nothing */
                    whole = 0;
                }
                /* With no claim to tell whose it is, a named stream does. */
                if ((whole || part) && !claimed)
                    streams = own_streams(handle, path, 1);
                if (streams) {
                    ok = streams > 0;
                } else if (whole || part) {
                    ok = delete_open(handle);
                    if (ok)
                        printf("Removed %s, left by an interrupted install.\n", path);
                } else {
                    /* At a published image's staged name what is not the
                     * image is another's and stays. */
                    ok = seen == WKCLAIM_ABSENT || (moved_here && seen == WKCLAIM_OPENED && read);
                }
                if (handle != INVALID_HANDLE_VALUE)
                    CloseHandle(handle);
            }
            unpin(&pinned);
        }
        if (!ok)
            printf("Could not remove an image of %s left by an interrupted install.\n", target);
    }
    if (hold != INVALID_HANDLE_VALUE)
        CloseHandle(hold);
    if (hold_long != INVALID_HANDLE_VALUE)
        CloseHandle(hold_long);
    if (key)
        RegCloseKey(key);
    return ok;
}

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

static LONG own_retiring_get(HKEY key, char *id)
{
    DWORD type, size = WKWDFX_OWN_ID_SIZE;
    LONG rc = RegQueryValueExA(key, OWN_RETIRING, NULL, &type, (BYTE *)id, &size);

    if (rc == ERROR_SUCCESS &&
        (type != REG_SZ || !size || id[size - 1] || strlen(id) + 1 != size))
        return ERROR_INVALID_DATA;
    return rc == ERROR_MORE_DATA ? ERROR_INVALID_DATA : rc;
}

/* PendingRoute by the boot publisher's own rule (wkwdfboot.c's
 * WkWdfReadRoute with the shared WkWdfRouteParse, off not allowed; its
 * buffer holds ten characters): 0 absent, 1 a route it promotes (*route),
 * -1 malformed (another type, too long or another word), -2 unreadable. */
static int own_pending_state(int *route)
{
    char text[16];
    DWORD type, size = sizeof(text);
    LONG rc = own_get(OWN_CONTROL, "PendingRoute", &type, text, &size);

    *route = WK_WDF_INVALID;
    if (rc == ERROR_FILE_NOT_FOUND)
        return 0;
    if (rc == ERROR_MORE_DATA)
        return -1;
    if (rc != ERROR_SUCCESS)
        return -2;
    if (type != REG_SZ || size > 10)
        return -1;
    *route = WkWdfRouteParse(text, size, 1, 0);
    return *route != WK_WDF_INVALID ? 1 : -1;
}

static int own_yielded(const OwnState *s);

/* routes: read PendingRoute. On NT 3.1 to 4.0 a run that may write reads
 * no route-wide value outside the publication guard (record 0101,
 * amendment for NT 3.1 to 3.51, "The route WKWDFX writes"). */
static int own_read_state(const char *root, OwnState *s, int routes)
{
    unsigned i, service;
    LONG rc;

    memset(s, 0, sizeof(*s));
    if (!WkwdfxPath(s->kmdf, root, "KMDF"))
        return WKWDFX_OWNERSHIP;
    for (i = 0; i < OWN_SLOTS; ++i) {
        OwnBuild *b = &s->build[i];
        HKEY key;
        char retiring[WKWDFX_OWN_ID_SIZE];
        LONG mark = ERROR_FILE_NOT_FOUND;
        int result = own_journal(i, 0, 0, &key);

        if (result != WKWDFX_OK)
            return result;
        rc = key ? own_record_get(key, &b->record) : ERROR_FILE_NOT_FOUND;
        if (key)
            mark = own_retiring_get(key, retiring);
        if (!i && key &&
            (own_boot_phase(key, &s->boot_phase) != ERROR_SUCCESS ||
             (rc == ERROR_SUCCESS && !b->record.manifest.sizes[WKWDFX_OWN_PUBLISHER] &&
              (s->boot_phase == WKCLAIM_BOOT_RETIRING || s->boot_phase == WKCLAIM_BOOT_RETIRED))))
            rc = ERROR_INVALID_DATA;
        if (key)
            RegCloseKey(key);
        if (rc == ERROR_FILE_NOT_FOUND) {
            if (mark != ERROR_FILE_NOT_FOUND)
                return WKWDFX_OWNERSHIP;
            continue;
        }
        if (rc != ERROR_SUCCESS || !WkwdfxEqual(root, b->record.root) ||
            b->record.manifest.machine != own_machine() ||
            !own_plan(&b->record, s->kmdf, b->folder, b->key, s->ntroot, s->owner, b->id) ||
            (i && (!s->build[0].id[0] || b->record.set_route || b->record.made_kmdf || b->record.made_owner_dir ||
                   b->record.owner != s->build[0].record.owner ||
                   b->record.manifest.machine != s->build[0].record.manifest.machine)))
            return WKWDFX_OWNERSHIP;
        if (mark == ERROR_SUCCESS && WkwdfxEqual(retiring, b->id))
            s->retiring |= 1u << i;
        else if (mark == ERROR_FILE_NOT_FOUND && (b->record.new_keys & OWN_RETIRED))
            s->retired |= 1u << i;
        else if (mark != ERROR_FILE_NOT_FOUND)
            return WKWDFX_OWNERSHIP;
    }
    if (!own_selected(s, OWN_CONTROL, &s->active) ||
        !own_selected(s, OWN_CONTROL "\\Boot", &s->boot))
        return WKWDFX_OWNERSHIP;
    if (routes || !OWN_LEGACY()) {
        int route;

        s->pending = own_pending_state(&route);
        /* A malformed one stands only where the install gave way to it,
         * which status reports with its own code. */
        if (s->pending == -2 ||
            (s->pending == 1 &&
             !WkwdfxOwnPendingRoute(route == WK_WDF_OWN ? "own" : "microsoft", s->active)) ||
            (s->pending == -1 && own_yielded(s) != 2))
            return WKWDFX_OWNERSHIP;
    }
    s->pending_route = s->pending == 1;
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

/* A claim's target is path and its staged name either of path's: the 8.3
 * name this release writes or the long one an earlier release recorded. */
static int own_claim_names(const WkclaimRecord *claim, const char *path)
{
    char staged[WKCLAIM_PATH];
    int form, ok = 0;

    for (form = WKCLAIM_STAGED_FILE; form <= WKCLAIM_EARLIER_FILE; ++form)
        ok |= WkclaimStagedPath(staged, path, (enum WkclaimStaged)form) &&
              WkwdfxEqual(claim->staged, staged);
    return ok && WkwdfxEqual(claim->target, path);
}

/* Check the journal before changing the boot selection. A partial install
 * or removal can leave an empty receipt key or a staged file claim. */
static int own_removal_journal(const OwnState *s)
{
    DWORD slot_children, children, values, i, count;
    unsigned slot;
    char path[WKCLAIM_PATH];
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
                 values == (DWORD)((b->id[0] != 0) + (!slot && s->boot_phase) +
                                   !!(s->retiring & (1u << slot)));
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
                 own_claim_names(&claim, path);
        }
        RegCloseKey(key);
        if (!ok || count != values)
            return 0;
    }
    return 1;
}

static int own_file_absent(const char *path)
{
    return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES && absent_at(path, GetLastError());
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Flushes": one judgement of an
 * installation by its journal's phase, for /SETUP status and every retry.
 * What a phase requires is checked whole (sizes and SHA-256 for images);
 * what it may lack is checked for what is there; a pending operation is
 * resumable only when the survivors fit its phase. The hosted pair (NT 3.1
 * to 4.0) is judged in full; a build with its own owner and publisher keeps
 * the checks of its own removal and upgrade. */
enum OwnPhase {
    OWN_PHASE_INSTALLED,      /* install or upgrade, route written */
    OWN_PHASE_STAGING,        /* install: the journal; staged folder and files */
    OWN_PHASE_NAMED,          /* install: the build's folder and images at their final names */
    OWN_PHASE_REGISTERED,     /* install: and its registration; ActiveBuild and the route may follow */
    OWN_PHASE_UPGRADE_BEFORE, /* the old build complete; the new one staging, named or registered */
    OWN_PHASE_UPGRADE_AFTER,  /* the new build complete; the old one being retired */
    OWN_PHASE_DETACHING,      /* removal: the own Route, PendingRoute and ActiveBuild going */
    OWN_PHASE_DETACHED,       /* removal: the builds being deleted */
    OWN_PHASE_YIELDED,        /* install, route yielded: finished, a user's PendingRoute stands */
    OWN_PHASE_REGISTERING,    /* install: and any part of its registration, each value as planned */
    OWN_PHASE_MALFORMED       /* install, route yielded, but to a PendingRoute the publisher refuses */
};

static const char *const own_phase_names[] = {
    "route written", "install, staging", "install, named", "install, registered",
    "upgrade, before ActiveBuild", "upgrade, after ActiveBuild", "removal, detaching",
    "removal, detached", "install, route yielded", "install, registering",
    "install, route yielded to a malformed pending route"
};

typedef struct {
    unsigned total, whole, unpublished, lost, gone, bad, held;
} OwnFiles;

typedef struct {
    unsigned total, present, bad;
} OwnPresent;

/* What path holds against the bytes of the size and SHA-256 given: 0
 * nothing, 1 those bytes, 2 a part of them (only where partial), -2 a file
 * that cannot be read now, -1 anything else. A part is a shorter plain file: a fill a reset cut. */
static int own_bytes_at(const char *path, unsigned long bytes, const unsigned char *digest,
                        int partial)
{
    WkclaimIdentity id;
    unsigned char seen[32];
    DWORD attrs;
    HANDLE file;
    enum WkclaimSeen state = examine(path, GENERIC_READ, &file, &id, &attrs);
    int rc = -1;

    if (state == WKCLAIM_ABSENT)
        return 0;
    if (state != WKCLAIM_OPENED)
        return -2;
    if (file != INVALID_HANDLE_VALUE &&
        !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) && !id.size_high) {
        if (id.size_low == bytes)
            rc = !digest_handle(file, seen) ? -2 : !memcmp(seen, digest, 32) ? 1 : -1;
        else if (partial && id.size_low < bytes)
            rc = 2;
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    return rc;
}

/* The names an image of the build can stand at before the volume flush
 * that precedes its registration (record 0101, amendment for NT 3.1 to
 * 3.51, "Flushes"), k = 3 * folder + file: the folder is the build's own
 * (0) or the long name an earlier release staged it at (1, <folder>.WKNEW);
 * the file is the image's final name (0), its staged name (1, <stem>.KNW)
 * or an earlier release's (2, <name>.KMDFNEW). Only 0 and 1 are written;
 * the others are read for an earlier release's build (OWN_NAME_USED). */
static int own_image_name(const OwnBuild *b, unsigned i, const char *target, int k, char *path)
{
    char folder[WKCLAIM_PATH], final[WKCLAIM_PATH];
    int file = k % 3, where = k / 3;

    if (!where) {
        if (strlen(target) >= WKCLAIM_PATH)
            return 0;
        strcpy(final, target);
    } else if (!own_stage_directory(folder, b->folder) ||
               !WkwdfxPath(final, folder, own_files[i])) {
        return 0;
    }
    if (file)
        return WkclaimStagedPath(path, final, file == 1 ? WKCLAIM_STAGED_FILE : WKCLAIM_EARLIER_FILE);
    strcpy(path, final);
    return 1;
}

/* Each name other than the final one holds the image's bytes, a part of
 * them where a fill may have been cut (the staged names), or nothing; one
 * that cannot be read now is the undo's to defer. */
static int own_image_survivors(const OwnBuild *b, unsigned i, const char *target, int names)
{
    char path[WKCLAIM_PATH];
    int k;

    for (k = 1; k < names; ++k)
        if (OWN_NAME_USED(b, k) &&
            (!own_image_name(b, i, target, k, path) ||
             own_bytes_at(path, own_size(&b->record, i), own_hash(&b->record, i), OWN_STAGED_NAME(k)) == -1))
            return 0;
    return 1;
}

/* The images in the build's folder, each checked at every name the
 * journal reserves for it: whole (published and verified at its final
 * name), unpublished (no claim, or a claim still staged: its bytes or a
 * part of them at a staged name, or nothing), lost (published, absent at
 * its final name, its bytes at a staged name or nowhere: a move a reset
 * lost, or a deletion), or bad (anything else at a reserved name, or an
 * unreadable claim). gone counts the lost ones too. Of a build whose
 * images are being placed, or that is being undone or retired, only an
 * image with no claim is judged: at the names of one with a claim the undo
 * goes by the file's identity and leaves the rest. */
static void own_survey_files(const OwnState *s, unsigned slot, OwnFiles *f)
{
    const OwnBuild *b = &s->build[slot];
    HKEY key = NULL;
    /* An earlier release's record does not say when its images were all
     * placed; it registered them after that. */
    int placing = (b->record.new_keys & OWN_SHORT) ? !!(b->record.new_keys & OWN_FILLING) : own_key_absent(b->key);
    int leaving = placing || s->boot_phase || ((s->retiring | s->retired) & (1u << slot));
    HANDLE hold = INVALID_HANDLE_VALUE;
    int others = leaving && b->record.made_build &&
                 own_folder_at(b->folder, &b->record.build_id, &hold) != OWN_FOLDER_OURS;
    int names = OWN_IMAGE_NAMES;
    char earlier[WKCLAIM_PATH];
    unsigned i;

    memset(f, 0, sizeof(*f));
    if (leaving && !(b->record.new_keys & OWN_SHORT) && own_stage_directory(earlier, b->folder) &&
        own_folder_at(earlier, &b->record.build_id, NULL) != OWN_FOLDER_OURS)
        names = 3;
    if (own_journal(slot, 1, 0, &key) != WKWDFX_OK) {
        f->bad = 1;
        if (hold != INVALID_HANDLE_VALUE)
            CloseHandle(hold);
        return;
    }
    for (i = 0; i < own_total(&b->record); ++i) {
        char target[WKCLAIM_PATH];
        unsigned char data[WKCLAIM_SIZE];
        DWORD type, size = sizeof(data);
        WkclaimRecord claim;
        LONG rc;

        if (!own_in_build_folder(slot, i))
            continue;
        ++f->total;
        if (!own_target(target, &b->record, slot, i, s->kmdf, b->folder)) {
            ++f->bad;
            continue;
        }
        rc = key ? RegQueryValueExA(key, own_files[i], NULL, &type, data, &size) : ERROR_FILE_NOT_FOUND;
        if (rc != ERROR_FILE_NOT_FOUND &&
            (rc != ERROR_SUCCESS || type != REG_BINARY || !WkclaimDecode(&claim, data, size))) {
            ++f->bad;
        } else if (others) {
            /* Another's folder in the build folder's place, none, or one
             * that cannot be read now: nothing in it is opened. */
            if (rc == ERROR_FILE_NOT_FOUND) {
                ++f->unpublished;
            } else {
                ++f->gone;
                ++f->lost;
            }
        } else if (!b->record.made_build && (b->record.new_keys & OWN_SHORT)) {
            /* No build folder made yet, so no image: what stands at its
             * name is somebody else's, and the undo leaves it. */
            if (rc == ERROR_FILE_NOT_FOUND)
                ++f->unpublished;
            else
                ++f->bad;
        } else if (rc == ERROR_FILE_NOT_FOUND || claim.state != WKCLAIM_PUBLISHED) {
            /* Not yet published: the staged names hold the bytes, a part,
             * or nothing. While the images are placed, and while a build is
             * undone or retired, what else is at the final name is somebody
             * else's and is left; else nothing is there unless the claimed
             * rename was made (its bytes there). */
            int final = leaving ? 0 : own_bytes_at(target, own_size(&b->record, i), own_hash(&b->record, i), 0);

            if (final < 0 || (final && rc == ERROR_FILE_NOT_FOUND) ||
                (!(leaving && rc == ERROR_SUCCESS) && !own_image_survivors(b, i, target, names)))
                ++f->bad;
            else
                ++f->unpublished;
        } else if (own_claim(&b->record, slot, i, target, &claim) && own_claim_matches(&claim, target)) {
            ++f->whole;
        } else if (!leaving && own_claim(&b->record, slot, i, target, &claim) && own_final_is(target, &claim) < 0) {
            ++f->held;
            ++f->bad;
        } else if (!leaving && (!own_file_absent(target) || !own_image_survivors(b, i, target, names))) {
            ++f->bad;
        } else {
            ++f->gone;
            ++f->lost;
        }
    }
    if (hold != INVALID_HANDLE_VALUE)
        CloseHandle(hold);
    if (key)
        RegCloseKey(key);
}

static void own_survey_values(const OwnValue *v, unsigned n, OwnPresent *p)
{
    unsigned i;

    p->total = n;
    p->present = p->bad = 0;
    for (i = 0; i < n; ++i) {
        LONG rc = own_compare(&v[i]);

        if (rc == ERROR_SUCCESS) {
            ++p->present;
        } else if (rc != ERROR_FILE_NOT_FOUND) {
            ++p->bad;
            printf("Own KMDF registry claim differs: %s under %s.\n", v[i].name, v[i].key);
        }
    }
}

/* What an install writes before ActiveBuild: the build's values and, for
 * the first build, the shared ones (the library's service and mapping,
 * KitRoot), without the route values and ActiveBuild. */
static unsigned own_registration(const OwnState *s, unsigned slot, OwnValue *v)
{
    const OwnBuild *b = &s->build[slot];

    if (slot)
        return own_build_values(s, b, v);
    return own_values(&b->record, v, b->key, s->ntroot, s->owner, b->id, SERVICE_BOOT_START,
                      SERVICE_DEMAND_START) - 1 - OWN_ROUTE_VALUES(&b->record);
}

/* A build not yet named by ActiveBuild. Its registration is written only
 * after the volume flush that makes its images' moves durable, so with
 * any registration every image is whole: registering while only some of
 * its values are written (each as planned), registered once all are;
 * without one each image may stand at a staged or final name, or nowhere
 * where a move was lost (staging while one is not yet published, named
 * once all are). The first build's selectable flag follows its whole
 * registration. */
static int own_new_build(const OwnState *s, unsigned slot, enum OwnPhase *phase)
{
    OwnValue v[OWN_REG_MAX];
    OwnFiles f;
    OwnPresent p;

    own_survey_files(s, slot, &f);
    own_survey_values(v, own_registration(s, slot, v), &p);
    *phase = !p.present ? (f.unpublished ? OWN_PHASE_STAGING : OWN_PHASE_NAMED) :
             p.present == p.total ? OWN_PHASE_REGISTERED : OWN_PHASE_REGISTERING;
    if (p.bad || f.bad)
        return 0;
    if (p.present)
        return f.whole == f.total &&
               (slot || !(s->build[0].record.new_keys & OWN_NAMED) || p.present == p.total);
    *phase = f.unpublished ? OWN_PHASE_STAGING : OWN_PHASE_NAMED;
    return slot || !(s->build[0].record.new_keys & OWN_NAMED);
}

/* A build its phase requires complete: every value and every image. */
static int own_build_complete(const OwnState *s, unsigned slot)
{
    const OwnBuild *b = &s->build[slot];
    OwnValue v[OWN_REG_MAX];

    return own_values_match(v, own_build_values(s, b, v), 0) &&
           own_verified(&b->record, slot, b->folder, s->kmdf, WKWDFX_FILE_COUNT);
}

/* A first record without a record of retirement and without the retired
 * flag is an earlier release's, which dropped the build's registration key
 * and claims and its files and folder and recorded nothing more. Retired
 * when nothing of the build is left: no registration key, no claim of an
 * image in its folder, and no folder under any of its names. Anything left
 * (a deletion a reset took back among it) is retired again; a guarded run
 * records the flag either way (own_sweep_guarded). */
static int own_first_gone(const OwnState *s)
{
    const OwnBuild *b = &s->build[0];
    char staged[WKCLAIM_PATH];
    HKEY key;
    unsigned i;
    int gone;

    if (!own_key_absent(b->key) || !own_file_absent(b->folder) ||
        own_journal(0, 1, 0, &key) != WKWDFX_OK)
        return 0;
    for (gone = 1, i = 0; key && gone && i < own_total(&b->record); ++i) {
        DWORD type, size = 0;

        gone = !own_in_build_folder(0, i) ||
               RegQueryValueExA(key, own_files[i], NULL, &type, NULL, &size) == ERROR_FILE_NOT_FOUND;
    }
    if (key)
        RegCloseKey(key);
    return gone && ((b->record.new_keys & OWN_SHORT) ||
                    (own_stage_directory(staged, b->folder) && own_file_absent(staged)));
}

/* Whether build i is earlier than the active one and not yet retired: an
 * upgrade slot while its record stands; the first build while its record
 * of retirement stands, or while its record does not say it retired and
 * something of it is left. Never the absence of the build's registration
 * key alone, which goes before its files. */
static int own_slot_earlier(const OwnState *s, unsigned i, unsigned long active)
{
    const OwnBuild *b = &s->build[i];

    return b->id[0] && b->record.manifest.sequence < active &&
           (i || (s->retiring & 1) ||
            (!(b->record.new_keys & OWN_RETIRED) && !own_first_gone(s)));
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Records, upgrade and
 * recovery": the install finished and gave way to the user's selection.
 * ActiveBuild names the first build of an ordered install; Route and
 * RouteSetBy are absent and a PendingRoute stands; the journal's route
 * decision is written, for a route WKWDFX would have written or for none
 * (a retry that found the user's PendingRoute), or still unset (a retry cut
 * before it journalled the decision). Beside a malformed PendingRoute the
 * RouteSetBy of a write cut before its Route can stand as well: nothing is
 * written until HOSTCTL has repaired the pending route. 1: a PendingRoute
 * the boot publisher promotes (its own parser), 2: a malformed one, 0:
 * not this state. */
static int own_yielded(const OwnState *s)
{
    const OwnRecord *first = &s->build[0].record;
    char text[16];

    if (s->active != 1 || !s->pending || !(first->new_keys & OWN_ORDERED) ||
        !(first->new_keys & OWN_NAMED) ||
        own_text_state("Route", text, sizeof(text)) != ERROR_FILE_NOT_FOUND ||
        (s->pending > 0 &&
         own_text_state(OWN_ROUTE_SET_BY, text, sizeof(text)) != ERROR_FILE_NOT_FOUND))
        return 0;
    return s->pending > 0 ? 1 : 2;
}

/* A build being deleted, judged for what is there: its registration goes
 * first, then its images and folder. */
static int own_build_leaving(const OwnState *s, unsigned slot, int shared)
{
    OwnValue v[OWN_REG_MAX];
    OwnFiles f;
    OwnPresent p;

    own_survey_files(s, slot, &f);
    own_survey_values(v, shared ? own_registration(s, slot, v) : own_build_values(s, &s->build[slot], v), &p);
    return !p.bad && !f.bad;
}

static int own_status_checked(OwnState *s);

/* Returns 1 when the survivors fit the phase; full adds, for an installed
 * build, the whole check of /SETUP status. */
static int own_phase(OwnState *s, enum OwnPhase *phase, int full)
{
    const OwnRecord *first = &s->build[0].record;
    int hosted = !first->owner, progress, yielded;
    unsigned i, newer = OWN_SLOTS, older = 0;
    unsigned long active;

    *phase = OWN_PHASE_INSTALLED;
    if (s->boot_phase) {
        OwnValue v;
        int selected = s->active != 0;

        own_value(&v, OWN_CONTROL, "Route", REG_SZ, 0, "own");
        selected |= own_compare(&v) == ERROR_SUCCESS;
        own_value(&v, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "own");
        selected |= own_compare(&v) == ERROR_SUCCESS;
        *phase = selected ? OWN_PHASE_DETACHING : OWN_PHASE_DETACHED;
        if (!hosted)
            return 1;
        for (i = 0; i < OWN_SLOTS; ++i)
            if (s->build[i].id[0] && !own_build_leaving(s, i, !i))
                return 0;
        return 1;
    }
    if (!s->active) {
        if (!hosted) {
            *phase = OWN_PHASE_REGISTERED;
            return 1;
        }
        /* NAMED goes to the journal once the registration is complete. */
        return own_new_build(s, 0, phase) &&
               (*phase == OWN_PHASE_REGISTERED || !(first->new_keys & OWN_NAMED));
    }
    active = s->build[s->active - 1].record.manifest.sequence;
    progress = s->active == 1 ? own_route_progress(first) : OWN_ROUTE_DONE;
    /* Route yielded: with the decision written or still unset. */
    yielded = own_yielded(s);
    if (yielded == 1 && progress != OWN_ROUTE_DONE && progress != OWN_ROUTE_DECIDE)
        yielded = 0;
    if (progress != OWN_ROUTE_DONE && !yielded) {
        /* ActiveBuild written; the route decision or its write remains. */
        *phase = OWN_PHASE_REGISTERED;
        return progress >= 0 && (first->new_keys & OWN_NAMED) && own_new_build(s, 0, phase) &&
               *phase == OWN_PHASE_REGISTERED;
    }
    for (i = 0; i < OWN_SLOTS; ++i) {
        const OwnBuild *b = &s->build[i];

        if (!b->id[0])
            continue;
        if (b->record.manifest.sequence > active)
            newer = i;
        /* The first record stays after its build retires (it owns the
         * shared registration): its build is earlier only while its key
         * remains. */
        else if (own_slot_earlier(s, i, active))
            older |= 1u << i;
    }
    if (newer < OWN_SLOTS) {
        enum OwnPhase staged;

        *phase = OWN_PHASE_UPGRADE_BEFORE;
        return !hosted || (own_build_complete(s, s->active - 1) && own_new_build(s, newer, &staged));
    }
    if (older || s->queued) {
        *phase = OWN_PHASE_UPGRADE_AFTER;
        if (!hosted)
            return 1;
        if (!own_build_complete(s, s->active - 1))
            return 0;
        for (i = 0; i < OWN_SLOTS; ++i) {
            OwnValue v[OWN_REG_MAX];
            OwnFiles f;
            OwnPresent p;

            if (!(older & (1u << i)))
                continue;
            own_survey_files(s, i, &f);
            own_survey_values(v, own_build_values(s, &s->build[i], v), &p);
            /* Its registration in part, then its images and folder. */
            /* An image held open now is the retirement's to report. */
            if (p.bad || f.bad > f.held || (p.present && f.whole + f.held < f.total))
                return 0;
        }
        return 1;
    }
    /* The install gave way to the user's selection: Route and RouteSetBy
     * absent, a PendingRoute the next boot promotes (or a malformed one). */
    *phase = yielded == 1 ? OWN_PHASE_YIELDED : yielded ? OWN_PHASE_MALFORMED : OWN_PHASE_INSTALLED;
    return !full || own_status_checked(s) == WKWDFX_OK;
}

static int own_phase_code(enum OwnPhase phase, int fits)
{
    if (!fits)
        return WKWDFX_STATUS_DAMAGED;
    switch (phase) {
    case OWN_PHASE_INSTALLED:
    case OWN_PHASE_YIELDED: return WKWDFX_OK;
    case OWN_PHASE_UPGRADE_BEFORE: return WKWDFX_STATUS_PENDING_UPGRADE;
    case OWN_PHASE_UPGRADE_AFTER: return WKWDFX_STATUS_PENDING_UPGRADE_AFTER;
    case OWN_PHASE_DETACHING:
    case OWN_PHASE_DETACHED: return WKWDFX_STATUS_PENDING_REMOVAL;
    case OWN_PHASE_MALFORMED: return WKWDFX_STATUS_ROUTE_MALFORMED;
    default: return WKWDFX_STATUS_PENDING_INSTALL;
    }
}

/* Every retry on NT 3.1 to 4.0 asks the same judgement as status: a
 * pending operation whose survivors do not fit its phase is damaged and
 * nothing is changed (an installed one goes to the removal's own checks);
 * an install that gave way to a malformed PendingRoute is left to HOSTCTL.
 * WKWDFX_OK, or the code the retry ends with. */
static void own_malformed_report(void);

static int own_retry_fits(OwnState *s)
{
    enum OwnPhase phase;
    int fits;

    if (!OWN_LEGACY() || !s->build[0].id[0])
        return WKWDFX_OK;
    fits = own_phase(s, &phase, 0);
    if (fits && phase == OWN_PHASE_MALFORMED) {
        own_malformed_report();
        return WKWDFX_STATUS_ROUTE_MALFORMED;
    }
    if (fits || phase == OWN_PHASE_INSTALLED || phase == OWN_PHASE_YIELDED)
        return WKWDFX_OK;
    printf("The unfinished KMDF operation (%s) does not fit its journal; nothing was changed.\n",
           own_phase_names[phase]);
    return WKWDFX_STATUS_DAMAGED;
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
        status = own_commit_system(key);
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
    if (!own_route_value(pending, 1) || !own_route_value(route, 1) ||
        !own_drop_written_route(&s->build[0].record))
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
        } else if (own_commit_system(journal_key) != ERROR_SUCCESS) {
            goto done;
        }
        if (!own_detach(s, pending, route))
            goto done;
        if (on_step)
            on_step(STEP_DETACHED);
        rc = WKWDFX_LOCKED;
        goto done;
    }
    if (action != WKCLAIM_BOOT_READY) {
        if (!own_put_boot_phase(journal_key, WKCLAIM_BOOT_RETIRING))
            goto done;
        if (on_step)
            on_step(STEP_BOOT_RETIRING);
    } else if (!s->publisher[0] && s->boot_phase == WKCLAIM_BOOT_UNRECORDED) {
        /* A hosted pair has no publisher phase: the journal names the
         * removal before detaching, so that /SETUP status tells a pending
         * removal from an install interrupted before its ActiveBuild. */
        if (!own_put_boot_phase(journal_key, WKCLAIM_BOOT_DETACHING))
            goto done;
        if (on_step)
            on_step(STEP_DETACHING);
    } else if (s->boot_phase && own_commit_system(journal_key) != ERROR_SUCCESS) {
        goto done;
    }
    if (!own_detach(s, pending, route))
        goto done;
    if (action == WKCLAIM_BOOT_READY) {
        if (on_step)
            on_step(STEP_DETACHED);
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
    if (status != ERROR_SUCCESS || own_commit_system(service_key) != ERROR_SUCCESS)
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

/* The end of a retirement: the build's record says it retired, then the
 * record of retirement is cleared. The first build's record stays for the
 * shared registration; an upgrade slot's goes after it, unless receipts for
 * moved service files keep it, and until then says that nothing at the
 * build's names is the build's any more. */
static int own_retire_clear(OwnState *s, unsigned slot, unsigned keep)
{
    OwnBuild *b = &s->build[slot];
    char path[WKCLAIM_PATH];
    HKEY key;
    int rc = own_journal(slot, 0, 0, &key);

    if (rc != WKWDFX_OK || !key)
        return WKWDFX_JOURNAL;
    rc = WKWDFX_WRITE;
    /* An earlier development installer's record (version 1) is never
     * written back: its removal deletes it in the same run. */
    if ((!slot || !keep) && b->record.version >= 2 && !(b->record.new_keys & OWN_RETIRED)) {
        b->record.new_keys |= OWN_RETIRED;
        if (!own_record_put(key, &b->record))
            goto done;
    }
    if (RegDeleteValueA(key, OWN_RETIRING) != ERROR_SUCCESS || own_commit_system(key) != ERROR_SUCCESS)
        goto done;
    s->retiring &= ~(1u << slot);
    rc = WKWDFX_OK;
    if (!slot || keep)
        goto done;
    if (RegDeleteValueA(key, OWN_RECORD_NAME) != ERROR_SUCCESS || own_commit_system(key) != ERROR_SUCCESS) {
        rc = WKWDFX_WRITE;
        goto done;
    }
    RegCloseKey(key);
    key = NULL;
    if (!own_journal_path(path, slot, 0) || !own_empty_key(path, 0))
        return WKWDFX_WRITE;
    b->id[0] = '\0';
done:
    if (key)
        RegCloseKey(key);
    return rc;
}

/* Keep receipts for moved service files after the pair retires. Their file
 * identities are needed to recognize the fixed service images. Record
 * 0101, amendment for NT 3.1 to 3.51, "Records, upgrade and recovery": the
 * record of retirement first, flushed; then the registration, the files
 * and folder, the volume flush after those deletions, the registry flush;
 * only then is the record cleared. The first build's retirement never
 * returns before its final volume flush, and leaves the shared
 * registration to the removal. */
/* A publication cut between its rename and its claim's last writing leaves
 * the image at its final name under a claim still staged; on FAT the rename
 * has changed its file index, which the claim's judgement alone cannot tell
 * from another file's (WKCLAIM_AMBIGUOUS). Here it can: the image's own
 * bytes, at the name the claim reserved, in the folder the journal made,
 * its folders held, and nothing left at the staged name. The claim takes
 * the identity it has there. While the staged file is there the rename was
 * not made: the claim stays on it, and the file at the final name is
 * somebody else's. */
static int own_settle_claims(const OwnState *s, unsigned slot)
{
    const OwnBuild *b = &s->build[slot];
    const OwnRecord *r = &b->record;
    HKEY key;
    unsigned i;
    int ok = 1;

    if (!r->made_build || own_journal(slot, 1, 0, &key) != WKWDFX_OK || !key)
        return 1;
    for (i = 0; ok && i < own_total(r); ++i) {
        char target[WKCLAIM_PATH];
        unsigned char data[WKCLAIM_SIZE], digest[32];
        DWORD type, size = sizeof(data), attrs;
        WkclaimRecord claim;
        WkclaimIdentity id;
        Pinned pinned;
        HANDLE file;

        if (!own_in_build_folder(slot, i) || !own_target(target, r, slot, i, s->kmdf, b->folder) ||
            RegQueryValueExA(key, own_files[i], NULL, &type, data, &size) != ERROR_SUCCESS ||
            type != REG_BINARY || !WkclaimDecode(&claim, data, size) || claim.state != WKCLAIM_STAGED ||
            !own_claim_names(&claim, target) || pin_folders(target, &pinned) != PIN_OK)
            continue;
        if (pinned.count && examine_handle(pinned.folder[pinned.count - 1], &id, &attrs) &&
            WkclaimSameDirectory(&r->build_id, &id, attrs) &&
            own_file_absent(claim.staged) && index_moves(target) > 0 &&
            examine(target, GENERIC_READ, &file, &id, &attrs) == WKCLAIM_OPENED &&
            file != INVALID_HANDLE_VALUE) {
            if (!(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                !id.size_high && id.size_low == own_size(r, i) && digest_handle(file, digest) &&
                !memcmp(digest, own_hash(r, i), sizeof(digest)) &&
                !memcmp(digest, claim.digest, sizeof(digest))) {
                claim.state = WKCLAIM_PUBLISHED;
                claim.id = id;
                ok = put_claim(key, own_files[i], &claim);
            }
            CloseHandle(file);
        }
        unpin(&pinned);
    }
    RegCloseKey(key);
    return ok;
}

static int own_retire(OwnState *s, unsigned slot, unsigned keep, WkwdfxWinStep on_step)
{
    OwnBuild *b = &s->build[slot];
    OwnValue values[OWN_REG_MAX];
    OwnPresent registered;
    unsigned n = own_build_values(s, b, values);
    HKEY key;
    int rc, ok;

    if (!own_values_match(values, n, 1))
        return WKWDFX_OWNERSHIP;
    rc = own_journal(slot, 0, 0, &key);
    if (rc != WKWDFX_OK || !key)
        return WKWDFX_JOURNAL;
    own_survey_values(values, n, &registered);
    /* An earlier release's build with its whole registration had all its
     * images placed before: nothing of it is at a staged name, and nothing
     * there now is taken for one. Kept before the registration goes. */
    if (OWN_STAGED_NAMES(&b->record) && b->record.version >= 2 && !(s->retiring & (1u << slot)) &&
        registered.present == registered.total) {
        b->record.new_keys |= OWN_SWEPT;
        if (!own_record_put(key, &b->record)) {
            RegCloseKey(key);
            return WKWDFX_WRITE;
        }
    }
    ok = RegSetValueExA(key, OWN_RETIRING, 0, REG_SZ, (const BYTE *)b->id,
                        (DWORD)strlen(b->id) + 1) == ERROR_SUCCESS && own_commit_system(key) == ERROR_SUCCESS;
    RegCloseKey(key);
    if (!ok)
        return WKWDFX_WRITE;
    s->retiring |= 1u << slot;
    if (on_step)
        on_step(STEP_RETIRE_RECORDED);
    while (n)
        if (!own_drop(&values[--n]))
            return WKWDFX_WRITE;
    if (on_step)
        on_step(STEP_RETIRE_UNREGISTERED);
    if (!own_settle_claims(s, slot))
        return WKWDFX_WRITE;
    /* What is the build's without a claim goes while the claims still tell
     * it from what is not; then the staged names are the claims' alone. */
    if (OWN_STAGED_NAMES(&b->record)) {
        if (!own_drop_unclaimed_files(b, slot, s->kmdf) ||
            (OWN_LEGACY() && !own_flush_volume(b->record.root)))
            return WKWDFX_WRITE;
        b->record.new_keys |= OWN_SWEPT;
        if (b->record.version >= 2) {
            if (own_journal(slot, 0, 0, &key) != WKWDFX_OK || !key)
                return WKWDFX_JOURNAL;
            ok = own_record_put(key, &b->record);
            RegCloseKey(key);
            if (!ok)
                return WKWDFX_WRITE;
        }
        if (on_step)
            on_step(STEP_RETIRE_SWEPT);
    }
    rc = own_files_op(&b->record, slot, b->folder, s->kmdf, NULL, keep, on_step);
    if (rc != WKWDFX_OK)
        return rc;
    if ((b->record.new_keys & 1) && !own_empty_key(b->key, 1))
        return WKWDFX_WRITE;
    if (!b->record.made_build && !own_drop_unclaimed_dir(b->folder, &b->record, OWN_MAKING_BUILD))
        return WKWDFX_WRITE;
    if (b->record.made_build && !own_drop_dirs(b->folder, &b->record.build_id, &b->record))
        return WKWDFX_LOCKED;
    if (on_step)
        on_step(STEP_RETIRE_DELETED);
    /* The record of retirement, with the build's record and its folder's
     * claim, stays until the deletions' volume is flushed and the
     * registry's deletions (the build's key among them) are too. */
    if ((OWN_LEGACY() && !own_flush_volume(b->record.root)) || !own_flush(OWN_SESSION))
        return WKWDFX_WRITE;
    if (on_step)
        on_step(STEP_RETIRE_FLUSHED);
    return own_retire_clear(s, slot, keep);
}

static unsigned own_keep(const OwnState *s, unsigned slot)
{
    return WkwdfxOwnServiceMask(slot, s->installed[0], s->installed[1]);
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Publication guard": the
 * writer mutex does not reach WDMHOST's boot publisher, so on NT 3.1 to 4.0
 * (whose capture runs in WDMHOST's start) every step that deletes or
 * retires a build a capture could select first secures the boot's view,
 * in this order: it takes the Service Control Manager's database lock
 * (under which no service can start) and holds it for the whole step,
 * asks for WDMHOST's state under the lock, and then reads the snapshot.
 * Running: the snapshot must be complete (Boot\Ready) and readable, and the
 * per-build checks keep every build it names until a restart. Exactly
 * SERVICE_STOPPED, or not registered: no capture can begin while the lock
 * is held; a snapshot that a start published before failing is still read
 * and its builds are kept, and an unreadable one refuses. Any other state,
 * or a lock not taken, refuses. A refusal is WKWDFX_GUARD, nothing
 * changed. A build no capture could ever select is outside the guard. The
 * SCM routines are taken at run time, as own_publisher_scm does (all in
 * NT 3.1's advapi32). Steps nest (a rollback runs the removal); the first
 * that needs the guard holds the lock until it ends. */
typedef SC_LOCK (WINAPI *OwnLockDatabase)(SC_HANDLE);
typedef BOOL (WINAPI *OwnUnlockDatabase)(SC_LOCK);
typedef BOOL (WINAPI *OwnQueryStatus)(SC_HANDLE, LPSERVICE_STATUS);

/* WDMHOST's state under the lock; every answer but UNLOCKED holds it. */
enum { OWN_HOST_UNLOCKED, OWN_HOST_STOPPED, OWN_HOST_ABSENT, OWN_HOST_RUNNING, OWN_HOST_OTHER };

static struct {
    SC_HANDLE manager;
    SC_LOCK lock;
    OwnUnlockDatabase unlock;
    OwnServiceAction close;
} own_scm_hold;

static int own_scm_guard_take(void)
{
    HMODULE advapi = GetModuleHandleA("advapi32.dll");
    OwnOpenManager openManager = advapi ? (OwnOpenManager)GetProcAddress(advapi, "OpenSCManagerA") : NULL;
    OwnOpenService openService = advapi ? (OwnOpenService)GetProcAddress(advapi, "OpenServiceA") : NULL;
    OwnLockDatabase lockDatabase = advapi ? (OwnLockDatabase)GetProcAddress(advapi, "LockServiceDatabase") : NULL;
    OwnQueryStatus queryStatus = advapi ? (OwnQueryStatus)GetProcAddress(advapi, "QueryServiceStatus") : NULL;
    SERVICE_STATUS status;
    SC_HANDLE service;
    DWORD error;
    int host;

    own_scm_hold.unlock = advapi ? (OwnUnlockDatabase)GetProcAddress(advapi, "UnlockServiceDatabase") : NULL;
    own_scm_hold.close = advapi ? (OwnServiceAction)GetProcAddress(advapi, "CloseServiceHandle") : NULL;
    if (!openManager || !openService || !lockDatabase || !queryStatus || !own_scm_hold.unlock || !own_scm_hold.close)
        return OWN_HOST_UNLOCKED;
    own_scm_hold.manager = openManager(NULL, NULL, SC_MANAGER_LOCK | SC_MANAGER_CONNECT);
    if (!own_scm_hold.manager)
        return OWN_HOST_UNLOCKED;
    own_scm_hold.lock = lockDatabase(own_scm_hold.manager);
    if (!own_scm_hold.lock) {
        own_scm_hold.close(own_scm_hold.manager);
        return OWN_HOST_UNLOCKED;
    }
    service = openService(own_scm_hold.manager, "WDMHOST", SERVICE_QUERY_STATUS);
    if (!service) {
        error = GetLastError();
        return error == ERROR_SERVICE_DOES_NOT_EXIST ? OWN_HOST_ABSENT : OWN_HOST_OTHER;
    }
    host = !queryStatus(service, &status) ? OWN_HOST_OTHER :
           status.dwCurrentState == SERVICE_STOPPED ? OWN_HOST_STOPPED :
           status.dwCurrentState == SERVICE_RUNNING ? OWN_HOST_RUNNING : OWN_HOST_OTHER;
    own_scm_hold.close(service);
    return host;
}

static void own_scm_guard_drop(void)
{
    own_scm_hold.unlock(own_scm_hold.lock);
    own_scm_hold.close(own_scm_hold.manager);
}

/* The snapshot WDMHOST's start published under the route root's Boot:
 * -1 unreadable, 0 none or naming no build, 1 naming one (ActiveBuild);
 * *complete when Boot\Ready exists. The publisher writes Route, then
 * ActiveBuild for the own route, then Ready (wkwdfboot.c). */
static int own_snapshot(int *complete)
{
    char route[16], id[WKWDFX_OWN_ID_SIZE];
    HKEY key;
    LONG rc, build;
    int own;

    *complete = 0;
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_CONTROL "\\Boot", 0, KEY_READ, &key);
    if (rc == ERROR_FILE_NOT_FOUND)
        return 0;
    if (rc != ERROR_SUCCESS)
        return -1;
    RegCloseKey(key);
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_CONTROL "\\Boot\\Ready", 0, KEY_READ, &key);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(key);
        *complete = 1;
    } else if (rc != ERROR_FILE_NOT_FOUND) {
        return -1;
    }
    rc = own_read_string(OWN_CONTROL "\\Boot", "Route", route, sizeof(route));
    build = own_read_string(OWN_CONTROL "\\Boot", "ActiveBuild", id, sizeof(id));
    own = rc == ERROR_SUCCESS && WkwdfxEqual(route, "own");
    if ((rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) ||
        (build != ERROR_SUCCESS && build != ERROR_FILE_NOT_FOUND) ||
        (rc == ERROR_SUCCESS && !own && !WkwdfxEqual(route, "microsoft") && !WkwdfxEqual(route, "off")) ||
        (build == ERROR_SUCCESS && rc == ERROR_SUCCESS && !own) ||
        (*complete && (rc != ERROR_SUCCESS || own != (build == ERROR_SUCCESS))))
        return -1;
    return build == ERROR_SUCCESS;
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Publication guard": a host
 * running without a snapshot because it skipped publication, the route
 * control key absent when it started. Under the lock, with the key still
 * absent and the host's volatile State unconfigured, its start is over and
 * published nothing, and no start can run while the lock is held, so no
 * capture overlaps and no build is captured this boot. */
static int own_host_unconfigured(int snapshot)
{
    char state[sizeof(OWN_HOST_UNCONFIGURED) + 1];
    LONG rc;

    if (snapshot || !own_key_absent(OWN_CONTROL))
        return 0;
    rc = own_read_string(OWN_HOST_MARKER, "State", state, sizeof(state));
    return rc == ERROR_SUCCESS && !strcmp(state, OWN_HOST_UNCONFIGURED);
}

static int (*own_guard_take)(void) = own_scm_guard_take;
static void (*own_guard_drop)(void) = own_scm_guard_drop;
static unsigned own_guard_depth, own_guard_owner;
/* Under the guard: no snapshot names a build, and WDMHOST is stopped, not
 * registered, or past its publication for the boot (its snapshot complete,
 * or its marker), so no capture holds a build or can take one while the
 * guard is held. */
static int own_guard_quiet;
/* The kit folder of the run, for the guard's refusal. */
static const char *own_guard_root;

/* Read under the lock, writing nothing: whether the guard's refusal has the
 * one cause a restart does not cure, an install that gave way to a
 * PendingRoute the publisher refuses at every start. */
static int own_guard_malformed(void)
{
    OwnState s;
    enum OwnPhase phase;

    return own_guard_root && own_read_state(own_guard_root, &s, 1) == WKWDFX_OK &&
           s.build[0].id[0] && own_phase(&s, &phase, 0) && phase == OWN_PHASE_MALFORMED;
}

static void own_malformed_report(void)
{
    printf("The pending KMDF route (PendingRoute) is malformed; nothing was changed. "
           "Repair it with HOSTCTL kmdf route, then retry.\n");
}

static int own_guard_begin(int needed)
{
    int host, snapshot = 0, complete = 0, unconfigured = 0, malformed = 0;
    const char *why = NULL;

    ++own_guard_depth;
    if (own_guard_owner || !needed || !OWN_LEGACY())
        return WKWDFX_OK;
    host = own_guard_take();
    if (host == OWN_HOST_UNLOCKED) {
        why = "The Service Control Manager's database could not be locked";
    } else {
        snapshot = own_snapshot(&complete);
        if (host == OWN_HOST_RUNNING && (snapshot < 0 || !complete) &&
            !(unconfigured = own_host_unconfigured(snapshot)))
            why = "WDMHOST is running without a KMDF snapshot";
        else if (host == OWN_HOST_OTHER)
            why = "WDMHOST is neither running nor stopped";
        else if (snapshot < 0)
            why = "The KMDF snapshot WDMHOST published cannot be read";
        if (why) {
            malformed = own_guard_malformed();
            own_guard_drop();
        }
    }
    if (why) {
        --own_guard_depth;
        if (malformed) {
            own_malformed_report();
            return WKWDFX_STATUS_ROUTE_MALFORMED;
        }
        printf("%s; nothing was changed. Restart Windows, then retry.\n", why);
        return WKWDFX_GUARD;
    }
    own_guard_owner = own_guard_depth;
    own_guard_quiet = !snapshot && (host != OWN_HOST_RUNNING || complete || unconfigured);
    return WKWDFX_OK;
}

static int own_guard_end(int rc)
{
    if (own_guard_owner && own_guard_owner == own_guard_depth) {
        own_guard_owner = 0;
        own_guard_quiet = 0;
        own_guard_drop();
    }
    --own_guard_depth;
    return rc;
}

/* Exit code 6 keeps one meaning on NT 3.1 to 4.0: a removal's detach is
 * complete and flushed, and a build the running boot captured stays until
 * a restart. Any other restart answer there is a failure that keeps the
 * journal for the next run. */
static int own_captured_kept;

static int own_result(int rc)
{
    return rc == WKWDFX_LOCKED && OWN_LEGACY() && !own_captured_kept ? WKWDFX_WRITE : rc;
}

/* Builds older than the active one not yet retired (own_slot_earlier):
 * the guard and maintain's restart answer follow the records of
 * retirement. */
static int own_earlier(const OwnState *s)
{
    unsigned i;
    unsigned long active;

    if (!s->active)
        return 0;
    active = s->build[s->active - 1].record.manifest.sequence;
    for (i = 0; i < OWN_SLOTS; ++i)
        if (own_slot_earlier(s, i, active))
            return 1;
    return 0;
}

/* Whether a removal deletes a build a capture could select: one that
 * ActiveBuild names or, as the journal shows, ever named (an earlier
 * build's record is taken as named), or an upgrade beside it. A first
 * install cut before its ActiveBuild is outside the guard, so that it is
 * undone even while a host started before the route key existed runs. */
static int own_removal_guarded(void)
{
    OwnRecord r;
    HKEY key;
    LONG status;
    char id[WKWDFX_OWN_ID_SIZE], path[WKCLAIM_PATH];
    unsigned slot;

    if (own_journal(0, 0, 0, &key) != WKWDFX_OK)
        return 1;
    if (!key)
        return 0;
    status = own_record_get(key, &r);
    RegCloseKey(key);
    if (status == ERROR_FILE_NOT_FOUND)
        return 0;
    if (status != ERROR_SUCCESS || OWN_IS_NAMED(&r) ||
        own_read_string(OWN_CONTROL, "ActiveBuild", id, sizeof(id)) != ERROR_FILE_NOT_FOUND)
        return 1;
    /* A route-wide change the removal would make (an own Route or
     * PendingRoute to delete, a marker): under the guard. PendingRoute is
     * read first: once it is absent none can be promoted (every writer of
     * one takes the writer mutex), so the reads after it hold. */
    {
        OwnValue v;

        if (own_text_state("PendingRoute", id, sizeof(id)) != ERROR_FILE_NOT_FOUND)
            return 1;
        if (own_route_reads)
            own_route_reads();
        own_value(&v, OWN_CONTROL, "Route", REG_SZ, 0, "own");
        if (own_compare(&v) != ERROR_ALREADY_EXISTS && own_compare(&v) != ERROR_FILE_NOT_FOUND)
            return 1;
        if (own_text_state(OWN_ROUTE_SET_BY, id, sizeof(id)) != ERROR_FILE_NOT_FOUND)
            return 1;
    }
    for (slot = 1; slot < OWN_SLOTS; ++slot)
        if (!own_journal_path(path, slot, 0) || !own_key_absent(path))
            return 1;
    return 0;
}

/* Same amendment: any helper run deletes a stale marker (no journal). */
static int own_stale_marker_run(void)
{
    OwnRecord r;
    HKEY key;
    LONG status;

    if (!OWN_LEGACY())
        return 1;
    if (own_journal(0, 0, 0, &key) != WKWDFX_OK)
        return 0;
    status = key ? own_record_get(key, &r) : ERROR_FILE_NOT_FOUND;
    if (key)
        RegCloseKey(key);
    if (status != ERROR_FILE_NOT_FOUND || own_text_state(OWN_ROUTE_SET_BY, r.root, sizeof(r.root)) ==
                                         ERROR_FILE_NOT_FOUND)
        return 1;
    /* A route-wide write: under the guard; refused, the marker waits for a
     * later run. */
    if (own_guard_begin(1) != WKWDFX_OK)
        return 1;
    return own_guard_end(own_drop_stale_marker());
}

static int own_sweep_guarded(OwnState *s, WkwdfxWinStep on_step);

static int own_sweep(OwnState *s, WkwdfxWinStep on_step)
{
    int rc = own_guard_begin(own_earlier(s));

    if (rc != WKWDFX_OK)
        return rc;
    /* The snapshot, read again under the guard. */
    if (OWN_LEGACY() && !own_selected(s, OWN_CONTROL "\\Boot", &s->boot))
        return own_guard_end(WKWDFX_OWNERSHIP);
    return own_guard_end(own_sweep_guarded(s, on_step));
}

static int own_sweep_guarded(OwnState *s, WkwdfxWinStep on_step)
{
    unsigned i;
    unsigned long active, boot;

    if (!s->active)
        return WKWDFX_OK;
    /* The side of an upgrade is ActiveBuild as it reached the disk: no
     * build goes before a flush of its key succeeded. */
    if (OWN_LEGACY() && !own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    active = s->build[s->active - 1].record.manifest.sequence;
    boot = s->boot ? s->build[s->boot - 1].record.manifest.sequence : 0;
    /* No capture holds a build or can take one while the guard is held: the
     * next capture selects the active build. */
    if (own_guard_quiet)
        boot = active;
    for (i = 0; i < OWN_SLOTS; ++i) {
        OwnBuild *b = &s->build[i];
        int rc;

        if (!b->id[0] || !WkwdfxOwnRetired(b->record.manifest.sequence, active, boot,
                                           s->queued || s->pending_route))
            continue;
        /* On NT 3.1 to 4.0 (a hosted pair, no receipts kept) a first build
         * recorded as retired has nothing left to retire. One an earlier
         * release retired goes through once more, which records it. */
        if (!i && OWN_LEGACY() && !(s->retiring & 1) && (b->record.new_keys & OWN_RETIRED))
            continue;
        rc = own_retire(s, i, own_keep(s, i), on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
    return WKWDFX_OK;
}

/* Whether the journal records a build a capture could select: a named
 * first build (an earlier build's record counts as named), an ActiveBuild,
 * an upgrade's record, or a record that cannot be read. */
static int own_selectable_journal(void)
{
    OwnRecord r;
    HKEY key;
    LONG status;
    char id[WKWDFX_OWN_ID_SIZE], path[WKCLAIM_PATH];
    unsigned slot;

    if (own_journal(0, 0, 0, &key) != WKWDFX_OK)
        return 1;
    if (!key)
        return 0;
    status = own_record_get(key, &r);
    RegCloseKey(key);
    if (status == ERROR_FILE_NOT_FOUND)
        return 0;
    if (status != ERROR_SUCCESS || OWN_IS_NAMED(&r) ||
        own_read_string(OWN_CONTROL, "ActiveBuild", id, sizeof(id)) != ERROR_FILE_NOT_FOUND)
        return 1;
    for (slot = 1; slot < OWN_SLOTS; ++slot)
        if (!own_journal_path(path, slot, 0) || !own_key_absent(path))
            return 1;
    return 0;
}

static int own_maintain(const char *root, int routes, WkwdfxWinStep on_step)
{
    OwnState s;
    int rc;

    if (!own_stale_marker_run())
        return WKWDFX_WRITE;
    rc = own_read_state(root, &s, routes);
    if (rc != WKWDFX_OK)
        return rc;
    /* The final SOFTWARE flush can fail after the journal disappears from
     * the live view. A retry with no record still has to flush that hive. */
    if (s.boot_phase || !s.build[0].id[0])
        return WkclaimWinRemoveOwn(root, on_step);
    rc = own_retry_fits(&s);
    if (rc != WKWDFX_OK)
        return rc;
    rc = own_sweep(&s, on_step);
    /* Same amendment, "Publication guard": the new build is selected and
     * the earlier one stays for the running boot (or the next one). */
    if (rc == WKWDFX_OK && OWN_LEGACY() && own_earlier(&s)) {
        printf("The new KMDF build is selected; the earlier one stays until Windows restarts. "
               "Restart Windows, then run Setup again to retire it.\n");
        rc = WKWDFX_DEFERRED;
    }
    return rc;
}

/* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes": on
 * NT 3.1 to 4.0 maintain reads Route, PendingRoute and RouteSetBy, and
 * decides by them, only under the publication guard, which it takes before
 * it reads anything whenever the journal records a build a capture could
 * select; a journal of none (an install cut before its build could be
 * selected) is read without the route. */
int WkclaimWinMaintainOwn(const char *root, WkwdfxWinStep on_step)
{
    int rc, needed;

    if (claim_test)
        return WKWDFX_USAGE;
    own_captured_kept = 0;
    needed = OWN_LEGACY() && own_selectable_journal();
    own_guard_root = root;
    rc = own_guard_begin(needed);
    if (rc != WKWDFX_OK)
        return rc;
    return own_result(own_guard_end(own_maintain(root, needed, on_step)));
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

static int own_remove_guarded(const char *root, WkwdfxWinStep on_step);

/* Record 0101, amendment for NT 3.1 to 3.51, "Publication guard": the
 * rollback of a build no capture could select (the journal's selectable
 * flag absent, no ActiveBuild, no route-wide change owed, as
 * own_removal_guarded found): under the writer mutex alone it deletes that
 * build's claimed files and folders and its registration, and writes no
 * Route, PendingRoute, RouteSetBy or ActiveBuild. The journal records the
 * removal first, so that status and the retry judge what survives a reset
 * as a removal. */
static int own_rollback_unselected(const char *root, WkwdfxWinStep on_step)
{
    OwnState s;
    HKEY key;
    unsigned i;
    int rc = own_read_state(root, &s, 0);

    if (rc != WKWDFX_OK)
        return rc;
    if (!s.build[0].id[0])
        return own_remove_without_record(&s);
    if (s.active || s.boot || s.build[0].record.owner || OWN_IS_NAMED(&s.build[0].record))
        return WKWDFX_OWNERSHIP;
    rc = own_retry_fits(&s);
    if (rc != WKWDFX_OK)
        return rc;
    if (!s.boot_phase) {
        rc = own_journal(0, 0, 0, &key);
        if (rc != WKWDFX_OK || !key)
            return WKWDFX_JOURNAL;
        rc = own_put_boot_phase(key, WKCLAIM_BOOT_DETACHING) ? WKWDFX_OK : WKWDFX_WRITE;
        RegCloseKey(key);
        if (rc != WKWDFX_OK)
            return rc;
        if (on_step)
            on_step(STEP_DETACHING);
    }
    rc = own_retire(&s, 0, 0, on_step);
    if (rc != WKWDFX_OK)
        return rc;
    if (on_step)
        on_step(STEP_RETIRED);
    for (i = 1; i < OWN_SLOTS; ++i)
        if (s.build[i].id[0]) {
            rc = own_retire(&s, i, 0, on_step);
            if (rc != WKWDFX_OK)
                return rc;
        }
    return own_remove_first(root, SERVICE_BOOT_START, SERVICE_DEMAND_START, 1, on_step);
}

int WkclaimWinRemoveOwn(const char *root, WkwdfxWinStep on_step)
{
    int rc, needed;

    if (claim_test)
        return WKWDFX_USAGE;
    own_captured_kept = 0;
    if (!own_stale_marker_run())
        return WKWDFX_WRITE;
    own_guard_root = root;
    needed = own_removal_guarded();
    if (OWN_LEGACY() && !needed)
        return own_result(own_rollback_unselected(root, on_step));
    rc = own_guard_begin(needed);
    return rc == WKWDFX_OK ? own_result(own_guard_end(own_remove_guarded(root, on_step))) : rc;
}

static int own_remove_guarded(const char *root, WkwdfxWinStep on_step)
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
    rc = own_read_state(root, &s, 1);
    if (rc != WKWDFX_OK)
        return rc;
    if (s.queued && !s.boot) {
        printf("Restart Windows to finish the pending KMDF renames, then retry removal.\n");
        return WKWDFX_LOCKED;
    }
    if (!s.build[0].id[0])
        return own_remove_without_record(&s);
    rc = own_retry_fits(&s);
    if (rc != WKWDFX_OK)
        return rc;
    /* Record 0101, amendment for NT 3.1 to 3.51, "Flushes": the side is
     * ActiveBuild as it reached the disk; nothing goes before that flush. */
    if (OWN_LEGACY() && !own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    captured = own_read_string(OWN_CONTROL "\\Boot", "Route",
                               captured_route, sizeof(captured_route));
    /* On NT 3.x a start can fail after its Route and before its build: a
     * snapshot naming no build (the guard has read it). */
    if (s.boot ? captured != ERROR_SUCCESS || !WkwdfxEqual(captured_route, "own") :
        captured != ERROR_FILE_NOT_FOUND &&
        (captured != ERROR_SUCCESS || (!WkwdfxEqual(captured_route, "off") &&
                                       !WkwdfxEqual(captured_route, "microsoft") &&
                                       !(OWN_LEGACY() && WkwdfxEqual(captured_route, "own")))))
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

        /* On NT 3.x and 4.0 the running boot's removal only takes back the
         * selection. An image that is missing or changed must not keep it:
         * the next start would capture the same build again. The run after
         * the restart judges each file by its claim. */
        if ((b->record.owner && !s.installed[0]) ||
            (!OWN_LEGACY() &&
             !own_verified(&b->record, s.boot - 1, b->folder, s.kmdf, WKWDFX_FILE_COUNT)))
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
                1 - OWN_ROUTE_VALUES(&b->record);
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
        own_captured_kept = 1;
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
        verdict = settle(&s.service_claim[service], own_fixed(&s, service), 0, on_step, &refused);
        if (verdict == WKCLAIM_AMBIGUOUS)
            ambiguous_kept(own_fixed(&s, service));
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
    if (on_step)
        on_step(STEP_RETIRED);
    for (i = 1; i < OWN_SLOTS; ++i)
        if (s.build[i].id[0]) {
            rc = own_retire(&s, i, 0, on_step);
            if (rc != WKWDFX_OK)
                return rc;
        }
    return own_remove_first(root, start, owner_start, 0, on_step);
}

static int own_publish(const char *previous, const char *next)
{
    OwnValue active;
    HKEY key;
    LONG rc;

    own_value(&active, OWN_CONTROL, "ActiveBuild", REG_SZ, 0, previous);
    if (own_compare(&active) != ERROR_SUCCESS ||
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_CONTROL, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        printf("Own KMDF build %s was not selected: ActiveBuild is not the expected one or cannot be opened.\n", next);
        return WKWDFX_WRITE;
    }
    rc = RegSetValueExA(key, "ActiveBuild", 0, REG_SZ, (const BYTE *)next, strlen(next) + 1);
    if (rc != ERROR_SUCCESS) {
        printf("Own KMDF build %s was not selected (status %ld).\n", next, (long)rc);
    } else {
        rc = own_commit_system(key);
        if (rc != ERROR_SUCCESS)
            printf("Own KMDF build %s was selected, but the selection may not be on the disk (status %ld).\n",
                   next, (long)rc);
    }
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
        rc = own_commit_system(key);
        RegCloseKey(key);
    }
    if (rc != ERROR_SUCCESS)
        printf("Could not flush the queued KMDF service rename (error %ld).\n", rc);
    return rc == ERROR_SUCCESS;
}

static int (*own_arm_image)(const char *, const char *) = own_arm;

static int own_filled(HKEY key, OwnRecord *record)
{
    record->new_keys &= ~OWN_FILLING;
    return own_record_put(key, record);
}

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
        !own_key_absent(b->key) || !own_file_absent(b->folder)) {
        printf("Own KMDF build %s was not staged: something is at %s or in its registry key; check it and "
               "delete it by hand.\n", b->id, b->folder);
        b->id[0] = '\0';
        return WKWDFX_OWNERSHIP;
    }
    b->record.new_keys = 1 | OWN_SHORT | OWN_FILLING;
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
        int ok = own_make_dir(b->folder, key, &b->record, OWN_MAKING_BUILD,
                              &b->record.made_build, &b->record.build_id, on_step);

        unpin(&pinned);
        if (ok) {
            if (on_step)
                on_step(151);
            rc = own_files_op(&b->record, slot, b->folder, s->kmdf, source, 0, on_step);
        }
    }
    /* NT 3.1 to 4.0: the images' volume before their registration, as for
     * a fresh install; no file is at a staged name from then on. */
    if (rc == WKWDFX_OK && OWN_LEGACY()) {
        if (!own_flush_volume(r->root))
            rc = WKWDFX_WRITE;
        else if (on_step)
            on_step(STEP_STAGED_VOLUME);
    }
    if (rc == WKWDFX_OK && !own_filled(key, &b->record))
        rc = WKWDFX_WRITE;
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
    char staged[WKCLAIM_PATH], earlier[WKCLAIM_PATH], before[65], after[65];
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
        if (!move || !WkclaimStagedPath(staged, target, WKCLAIM_STAGED_FILE) ||
            !WkclaimStagedPath(earlier, target, WKCLAIM_EARLIER_FILE))
            goto done;
        /* A complete stage an earlier release left at its long staged name
         * is finished as it is. */
        if (own_stub_input(earlier, &work) == 1) {
            WkSha256(work.data, work.size, seen);
            if (!memcmp(wanted, seen, sizeof(wanted)))
                strcpy(staged, earlier);
        }
        free((void *)work.data);
        work.data = NULL;
        work.size = 0;
        if (strcmp(staged, earlier)) {
            tmp = fill_new(source, staged, &error);
            if (tmp != INVALID_HANDLE_VALUE)
                CloseHandle(tmp);
        }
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
         own_commit_system(parameters) != ERROR_SUCCESS))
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

/* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes":
 * the build's volume is flushed after its last rename and before the
 * ActiveBuild naming it, since record 0095 allows a rename to be lost after
 * its file was flushed (FlushFileBuffers on the volume, \\.\X:, writes out
 * the directory entries a FAT volume keeps in memory as well). The own KMDF
 * is planned only in a kit folder on a drive letter (own_plan), so a UNC
 * kit never gets here; a drive whose volume cannot be opened or flushed (a
 * network drive among them) fails the step. */
static int own_volume_flush_native(const char *root)
{
    char volume[8];
    HANDLE handle;
    DWORD error = ERROR_SUCCESS;

    if (!root[0] || root[1] != ':') {
        printf("The KMDF framework needs the kit folder on a local drive.\n");
        return 0;
    }
    sprintf(volume, "\\\\.\\%c:", root[0]);
    handle = CreateFileA(volume, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, 0, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        error = GetLastError();
    } else {
        if (!FlushFileBuffers(handle))
            error = GetLastError();
        CloseHandle(handle);
    }
    if (handle == INVALID_HANDLE_VALUE || error != ERROR_SUCCESS) {
        printf("Could not flush the volume %s (error %lu).\n", volume, (unsigned long)error);
        return 0;
    }
    return 1;
}

static int (*own_volume_flush)(const char *) = own_volume_flush_native;

static int own_flush_volume(const char *root)
{
    return own_volume_flush(root);
}

/* The SYSTEM hive is on Windows' drive, which need not be the kit's. */
static void own_hive_volume_native(void)
{
    char windows[WKCLAIM_PATH];
    UINT n = GetWindowsDirectoryA(windows, sizeof(windows));

    if (n && n < sizeof(windows))
        own_volume_flush_native(windows);
}

static void (*own_hive_volume)(void) = own_hive_volume_native;

/* Flushes the SYSTEM hive, and on NT 3.1 to 4.0 Windows' volume right after.
 * A hive that grew has its new length on the disk only once the file system
 * writes the file's record, seconds later when left to itself, and the OS
 * loader of these releases reads the volume without its log: until then a
 * power cut leaves SYSTEM and SYSTEM.ALT cut short and Windows does not
 * start. The volume's flush is reported and fails nothing. */
static LONG own_commit_system(HKEY key)
{
    LONG rc = RegFlushKey(key);

    if (rc == ERROR_SUCCESS && OWN_LEGACY())
        own_hive_volume();
    return rc;
}

static int own_route_choice(OwnRecord *r, int retry);

/* Same amendment, "Recovery by operation": an install retry that finds its
 * ActiveBuild finishes the route write its journal decided, deciding it
 * first when the reset came before the decision; each step counts once its
 * flush succeeded. */
static int own_finish_install(OwnState *s, WkwdfxWinStep on_step)
{
    OwnRecord *r = &s->build[0].record;
    HKEY key;
    int rc;

    if (!own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    if (!(r->new_keys & OWN_DECIDED)) {
        rc = own_route_choice(r, 1);
        if (rc != WKWDFX_OK)
            return rc;
        r->new_keys |= OWN_DECIDED;
        rc = own_journal(0, 0, 0, &key);
        if (rc != WKWDFX_OK || !key)
            return WKWDFX_JOURNAL;
        rc = own_record_put(key, r) ? WKWDFX_OK : WKWDFX_WRITE;
        RegCloseKey(key);
        if (rc != WKWDFX_OK)
            return rc;
        if (on_step)
            on_step(STEP_DECIDED);
    }
    return own_finish_route(r, on_step);
}

/* An upgrade to another package than r cut before its ActiveBuild, which no
 * start captured (the guard is held): undone, not waited for, since its
 * media need not come back. */
static int own_undo_abandoned(OwnState *s, const OwnRecord *r, WkwdfxWinStep on_step)
{
    unsigned i;
    int rc;

    for (i = 0; i < OWN_SLOTS; ++i) {
        const OwnBuild *b = &s->build[i];

        if (!b->id[0] || r->owner || s->boot == i + 1 ||
            b->record.manifest.sequence <= s->build[s->active - 1].record.manifest.sequence ||
            (b->record.manifest.sequence == r->manifest.sequence && own_same_payload(r, &b->record)))
            continue;
        printf("The unfinished upgrade to own KMDF build %s is undone.\n", b->id);
        rc = own_retire(s, i, 0, on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
    return WKWDFX_OK;
}

static int own_install_upgrade_guarded(const OwnRecord *r, const char *source, WkwdfxWinStep on_step);

/* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes": on
 * NT 3.1 to 4.0 a retry or an upgrade over a named build reads, decides and
 * writes the route only under the publication guard, which it takes before
 * it reads anything, so that no promotion runs between its reads. */
static int own_install_upgrade(const OwnRecord *r, const char *source, WkwdfxWinStep on_step)
{
    int rc = own_guard_begin(1);

    return rc == WKWDFX_OK ? own_guard_end(own_install_upgrade_guarded(r, source, on_step)) : rc;
}

static int own_install_upgrade_guarded(const OwnRecord *r, const char *source, WkwdfxWinStep on_step)
{
    OwnState s;
    OwnBuild *active, *b;
    OwnValue values[OWN_REG_MAX], route;
    const WkwdfxOwnManifest *installed;
    unsigned i, n, slot, free_slot;
    unsigned keep;
    unsigned long boot;
    int rc = own_read_state(r->root, &s, 1);

    if (rc != WKWDFX_OK || !s.active)
        return rc == WKWDFX_OK ? WKWDFX_OWNERSHIP : rc;
    rc = own_retry_fits(&s);
    if (rc != WKWDFX_OK)
        return rc;
    if (s.boot_phase)
        return WKWDFX_LOCKED;
    /* Record 0101, amendment for NT 3.1 to 3.51, "Flushes": the side is
     * ActiveBuild as it reached the disk. */
    if (OWN_LEGACY() && !own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    if (s.active == 1 && own_route_progress(&s.build[0].record) != OWN_ROUTE_DONE) {
        rc = own_finish_install(&s, on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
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
    if (!own_values_match(values + i, n - i - 1 - OWN_ROUTE_VALUES(&s.build[0].record), 0))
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
        /* The media's build is the active one: an upgrade from others, cut
         * before its commit point, is not to be finished. */
        rc = own_undo_abandoned(&s, r, on_step);
        if (rc != WKWDFX_OK)
            return rc;
        if (!r->owner || own_keep(&s, s.active - 1) == 3 || s.queued)
            return own_sweep(&s, on_step);
    }

    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    if (s.pending_route || own_compare(&route) != ERROR_SUCCESS) {
        printf("An own KMDF upgrade requires the own route and no pending route change.\n");
        return OWN_LEGACY() ? WKWDFX_ROUTE : WKWDFX_OWNERSHIP;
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
    if (rc == WKWDFX_OK)
        rc = own_undo_abandoned(&s, r, on_step);
    if (rc != WKWDFX_OK) {
        printf("An earlier or unfinished own KMDF build could not be retired; the new one was not staged.\n");
        return rc;
    }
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
         * If the owner has already moved, preserve its receipt. One whose
         * retirement began is retired first, however whole it still is. */
        n = own_build_values(&s, b, values);
        if (((s.retiring | s.retired) & (1u << slot)) || !own_values_match(values, n, 0) ||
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
    /* The new build's volume flushed before its ActiveBuild. */
    if (OWN_LEGACY()) {
        if (!own_volume_flush(r->root))
            return WKWDFX_WRITE;
        if (on_step)
            on_step(STEP_UPGRADE_VOLUME);
    }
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


static int own_text_present(LONG rc, int *unreadable)
{
    if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
        return 0;
    if (rc != ERROR_SUCCESS && rc != ERROR_INVALID_DATA && rc != ERROR_MORE_DATA)
        *unreadable = 1;
    return 1;
}

/* Same amendment, "The route WKWDFX writes": read under the writer mutex,
 * the legacy question asked with the boot publisher's predicate. */
static int own_route_choice(OwnRecord *r, int retry)
{
    char route[sizeof("microsoft")], pending[sizeof("microsoft")];
    LONG rc = own_read_string(OWN_CONTROL, "Route", route, sizeof(route));
    int unreadable = 0, legacy = WK_WDF_OFF, present, pending_present;
    enum WkwdfxOwnRoute choice;

    present = own_text_present(rc, &unreadable);
    if (present && rc != ERROR_SUCCESS)
        strcpy(route, "?");
    if (own_route_reads)
        own_route_reads();
    pending_present = own_text_present(own_read_string(OWN_CONTROL, "PendingRoute", pending,
                                                       sizeof(pending)), &unreadable);
    /* Other systems keep their earlier route write: own when Route is absent. */
    if (!present && !unreadable && WkwdfxOwnLegacyScope(GetVersion()) &&
        WkWdfLegacyRouteA(&legacy) != ERROR_SUCCESS)
        unreadable = 1;
    choice = WkwdfxOwnRouteChoice(present ? route : NULL, unreadable, pending_present,
                                  legacy == WK_WDF_MICROSOFT);
    if (retry && (choice == WKWDFX_ROUTE_PENDING || choice == WKWDFX_ROUTE_REFUSE)) {
        /* A retry after ActiveBuild: the route that is there stays, and
         * WKWDFX owns none (an unreadable one is retried). */
        r->set_route = 0;
        if (unreadable)
            return WKWDFX_WRITE;
        printf("The KMDF route stays as it is; WKWDFX writes none.\n");
        return WKWDFX_OK;
    }
    switch (choice) {
    case WKWDFX_ROUTE_WRITE_OWN:
        r->set_route = OWN_ROUTE_SET_OWN;
        return WKWDFX_OK;
    case WKWDFX_ROUTE_WRITE_MICROSOFT:
        r->set_route = OWN_ROUTE_SET_MICROSOFT;
        return WKWDFX_OK;
    case WKWDFX_ROUTE_KEEP_MICROSOFT:
        r->set_route = 0;
        return WKWDFX_OK;
    case WKWDFX_ROUTE_PENDING:
        printf("A KMDF route change is pending. Restart Windows, then retry.\n");
        return WKWDFX_ROUTE;
    default:
        printf("The KMDF route selection cannot be read, names the RDC framework with none "
               "installed, or names neither framework.\n");
        return WKWDFX_ROUTE;
    }
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Records, upgrade and
 * recovery": a retry of an ordered first install cut while registering
 * (or once registered, before its ActiveBuild) rewrites the build's full
 * registration and flushes it before anything else, then goes on as the
 * install would: its route question, the selectable flag, ActiveBuild,
 * the decided route. ActiveBuild never changes while registering.
 * OWN_NOT_RESUMED when it is not such an install (the retry undoes it and
 * starts afresh). */
#define OWN_NOT_RESUMED (-1)

static int own_resume_install(const OwnRecord *r, WkwdfxWinStep on_step)
{
    OwnState s;
    OwnRecord *first = &s.build[0].record;
    OwnValue values[OWN_REG_MAX];
    enum OwnPhase phase;
    unsigned i, n;
    DWORD choice;
    HKEY key;
    LONG seen;
    int rc = own_read_state(r->root, &s, 1), put;

    if (rc != WKWDFX_OK)
        return rc;
    if (s.active || s.boot_phase || !s.build[0].id[0] || first->owner ||
        !(first->new_keys & OWN_ORDERED) || !own_same_payload(r, first))
        return OWN_NOT_RESUMED;
    rc = own_retry_fits(&s);
    if (rc != WKWDFX_OK)
        return rc;
    (void)own_phase(&s, &phase, 0);
    if (phase != OWN_PHASE_REGISTERING && phase != OWN_PHASE_REGISTERED)
        return OWN_NOT_RESUMED;
    n = own_registration(&s, 0, values);
    for (i = 0; i < n; ++i) {
        seen = own_compare(&values[i]);
        if (seen == ERROR_SUCCESS)
            continue;
        if (seen != ERROR_FILE_NOT_FOUND)
            return WKWDFX_STATUS_DAMAGED;
        if (own_put(&values[i]) != 1)
            return WKWDFX_WRITE;
        if (on_step)
            on_step(140 + i);
    }
    /* A value a reset left in memory only reaches the disk here. */
    if (!own_flush(OWN_CONTROL))
        return WKWDFX_WRITE;
    rc = own_route_choice(first, 0);
    if (rc != WKWDFX_OK) {
        printf("The interrupted install's registration was completed; its build was not selected.\n");
        return rc;
    }
    choice = first->set_route;
    first->set_route = 0;
    rc = own_journal(0, 0, 0, &key);
    if (rc != WKWDFX_OK || !key)
        return WKWDFX_JOURNAL;
    rc = WKWDFX_WRITE;
    if (!(first->new_keys & OWN_NAMED)) {
        first->new_keys |= OWN_NAMED;
        if (!own_record_put(key, first))
            goto done;
        if (on_step)
            on_step(STEP_NAMED);
    }
    n = own_values(first, values, s.build[0].key, s.ntroot, s.owner, s.build[0].id,
                   SERVICE_BOOT_START, SERVICE_DEMAND_START);
    put = own_put(&values[n - 1]);
    if (put != 1)
        goto done;
    if (on_step)
        on_step(STEP_ACTIVE);
    first->set_route = choice;
    first->new_keys |= OWN_DECIDED;
    if (!own_record_put(key, first))
        goto done;
    RegCloseKey(key);
    key = NULL;
    if (on_step)
        on_step(STEP_DECIDED);
    rc = own_finish_route(first, on_step);
    if (rc == WKWDFX_OK)
        printf("Published own KMDF build %s.\n", s.build[0].id);
done:
    if (key)
        RegCloseKey(key);
    return rc;
}

static int own_install(const char *source, const char *root, WkwdfxWinStep on_step)
{
    OwnRecord r, previous;
    OwnValue values[OWN_REG_MAX], active;
    WkwdfxBlob bytes;
    WkwdfxImage image;
    HKEY journal_key;
    Pinned pinned;
    char kmdf[WKCLAIM_PATH], directory[WKCLAIM_PATH], buildkey[WKCLAIM_PATH];
    char ntroot[WKCLAIM_PATH], owner[WKCLAIM_PATH], id[WKWDFX_OWN_ID_SIZE], path[WKCLAIM_PATH];
    unsigned char digest[32];
    const char *keys[OWN_KEY_COUNT];
    unsigned i, n, machine, ordered = 0, undone = 0;
    unsigned long manifest_size;
    LONG status;
    DWORD attrs, choice = 0;
    int rc, ok;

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
    /* Record 0101, amendment for NT 3.1 to 3.51: every name the kit makes is
     * 8.3, the build folder x86-<sequence> included. */
    if (machine == 0x14c && r.manifest.sequence > WKWDFX_OWN_X86_SEQUENCE_MAX) {
        printf("The own KMDF manifest's x86 build sequence %lu is above %lu, so its build folder "
               "would have no 8.3 name. Nothing was changed.\n", r.manifest.sequence,
               WKWDFX_OWN_X86_SEQUENCE_MAX);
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
    if (!own_stale_marker_run())
        return WKWDFX_WRITE;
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
        if (OWN_LEGACY()) {
            rc = own_resume_install(&r, on_step);
            if (rc != OWN_NOT_RESUMED)
                return rc;
            /* A route this install would refuse is refused before the
             * interrupted one is undone. (An unordered journal can hold a
             * route of its own.) */
            if (previous.new_keys & OWN_ORDERED) {
                rc = own_route_choice(&r, 0);
                if (rc != WKWDFX_OK) {
                    own_nothing_changed();
                    return rc;
                }
            }
        }
        rc = WkclaimWinRemoveOwn(r.root, on_step);
        if (rc != WKWDFX_OK)
            return rc;
        undone = 1;
        printf("The interrupted install was undone.\n");
        rc = own_journal(0, 0, 0, &journal_key);
        if (rc != WKWDFX_OK)
            return rc;
        status = journal_key ? own_record_get(journal_key, &previous) : ERROR_FILE_NOT_FOUND;
        rc = WKWDFX_OWNERSHIP;
    }
    if (status != ERROR_FILE_NOT_FOUND || !own_key_absent(buildkey) ||
        !own_key_absent(OWN_SERVICE) || (r.owner && (!own_key_absent(OWN_OWNER) || !own_key_absent(OWN_BOOT))))
        goto close;
    /* The route first: a pending change refuses with its own text. */
    rc = own_route_choice(&r, 0);
    if (rc != WKWDFX_OK) {
        if (!undone)
            own_nothing_changed();
        goto close;
    }
    /* Record 0101, amendment for NT 3.1 to 3.51: on NT 3.1 to 4.0 the route
     * goes last, after the decision is journalled (see below). */
    ordered = OWN_LEGACY() && !r.owner;
    choice = r.set_route;
    if (ordered) {
        r.set_route = 0;
        r.new_keys |= OWN_ORDERED;
    }
    {
        OwnState s;

        rc = own_read_state(r.root, &s, 1);
        if (rc != WKWDFX_OK)
            goto close;
        if (s.queued) {
            rc = WKWDFX_LOCKED;
            goto close;
        }
        rc = WKWDFX_OWNERSHIP;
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
    if (!own_file_absent(directory))
        goto close;
    if (!journal_key) {
        rc = own_journal(0, 0, 1, &journal_key);
        if (rc != WKWDFX_OK)
            return rc;
    }
    rc = WKWDFX_WRITE;
    r.new_keys |= OWN_SHORT | OWN_FILLING;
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
    ok = !ok || own_make_dir(kmdf, journal_key, &r, OWN_MAKING_KMDF, &r.made_kmdf, &r.kmdf_id, on_step);
    unpin(&pinned);
    if (!ok)
        goto rollback;
    if (r.manifest.machine == 0x8664) {
        if (pin_folders(path, &pinned) != PIN_OK)
            goto rollback;
        ok = own_make_dir(path, journal_key, &r, OWN_MAKING_OWNER, &r.made_owner_dir, &r.owner_dir_id, on_step);
        unpin(&pinned);
        if (!ok)
            goto rollback;
    }
    if (pin_folders(directory, &pinned) != PIN_OK) {
        printf("Could not hold the parent folders for %s.\n", directory);
        goto rollback;
    }
    ok = own_make_dir(directory, journal_key, &r, OWN_MAKING_BUILD, &r.made_build, &r.build_id, on_step);
    unpin(&pinned);
    if (!ok)
        goto rollback;
    rc = own_files_op(&r, 0, directory, kmdf, source, 0, on_step);
    if (rc != WKWDFX_OK) {
        printf("Could not publish the own KMDF build files to %s (status %d).\n", directory, rc);
        goto rollback;
    }
    rc = WKWDFX_WRITE;
    /* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes":
     * the build's folder and images at their final names, then the
     * volume, so that a registration that survives a reset always names
     * files on disk. */
    if (ordered) {
        if (!own_volume_flush(r.root))
            goto rollback;
        if (on_step)
            on_step(STEP_VOLUME);
    }
    if (!own_filled(journal_key, &r))
        goto rollback;
    for (i = 0; i < n - ordered; ++i) {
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
    if (ordered) {
        /* The registration flushed: the journal's flag that the build may
         * now be selected, then ActiveBuild, the decided route in the
         * journal, RouteSetBy, Route. Every Route a capture reads names a
         * complete build. No promotion can run meanwhile: the install
         * refused any PendingRoute and holds the writer mutex, which every
         * PendingRoute writer takes. */
        r.new_keys |= OWN_NAMED;
        if (!own_record_put(journal_key, &r))
            goto rollback;
        if (on_step)
            on_step(STEP_NAMED);
        ok = own_put(&values[n - 1]);
        if (!ok)
            goto rollback;
        if (ok != 1) {
            /* Written, its flush failed: a capture may read it. Keep the
             * build and the journal; a retry flushes, then finishes. */
            RegCloseKey(journal_key);
            return WKWDFX_WRITE;
        }
        if (on_step)
            on_step(STEP_ACTIVE);
        r.set_route = choice;
        r.new_keys |= OWN_DECIDED;
        rc = own_record_put(journal_key, &r) ? WKWDFX_OK : WKWDFX_WRITE;
        RegCloseKey(journal_key);
        if (rc != WKWDFX_OK)
            return rc;
        if (on_step)
            on_step(STEP_DECIDED);
        rc = own_finish_route(&r, on_step);
        if (rc != WKWDFX_OK)
            return rc;
    } else {
        RegCloseKey(journal_key);
    }
    printf("Published own KMDF build %s.\n", id);
    if (r.set_route == OWN_ROUTE_SET_MICROSOFT)
        printf("Microsoft's KMDF framework stays selected; HOSTCTL kmdf route own selects the RDC framework.\n");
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

/* Record 0101, amendment for NT 3.1 to 3.51, "The route WKWDFX writes": on
 * NT 3.1 to 4.0 the install, a fresh one included, reads Route,
 * PendingRoute and RouteSetBy, decides and writes the route only under the
 * publication guard, taken before anything is read (the bootstrap of a
 * host started before the route key existed included). */
static int own_host_refused(void)
{
    char state[sizeof(OWN_HOST_NO_PROCESSORS)];

    if (!OWN_LEGACY() ||
        own_read_string(OWN_CONTROL "\\Host", "State", state, sizeof(state)) != ERROR_SUCCESS ||
        strcmp(state, OWN_HOST_NO_PROCESSORS))
        return 0;
    printf("WDMHOST refused the KMDF framework on this computer's processors at this start; its log "
           "names the check. Nothing was changed.\n");
    return 1;
}

int WkclaimWinInstallOwn(const char *source, const char *root, WkwdfxWinStep on_step)
{
    int rc;

    if (claim_test)
        return WKWDFX_USAGE;
    own_captured_kept = 0;
    own_guard_root = root;
    rc = own_guard_begin(1);
    if (rc != WKWDFX_OK)
        return rc;
    if (own_host_refused())
        return own_guard_end(WKWDFX_PROCESSORS);
    return own_result(own_guard_end(own_install(source, root, on_step)));
}

/* Record 0101, amendment for NT 3.1 to 3.51, "Records, upgrade and
 * recovery": the read-only status of the own KMDF in one kit folder, which
 * the Program Manager wizard's receipts follow. Nothing is written. */
static const char *own_status_name(int rc)
{
    switch (rc) {
    case WKWDFX_OK: return "installed";
    case WKWDFX_STATUS_ABSENT: return "absent";
    case WKWDFX_STATUS_PENDING_INSTALL: return "pending install";
    case WKWDFX_STATUS_PENDING_UPGRADE: return "pending upgrade, before its commit point";
    case WKWDFX_STATUS_PENDING_UPGRADE_AFTER: return "pending upgrade, after its commit point";
    case WKWDFX_STATUS_PENDING_REMOVAL: return "pending removal";
    case WKWDFX_OWNERSHIP: return "another owner";
    case WKWDFX_STATUS_ROUTE_MALFORMED: return "damaged: the pending KMDF route is malformed";
    default: return "damaged";
    }
}

static int own_status_checked(OwnState *s)
{
    OwnValue values[OWN_REG_MAX];
    unsigned i, n, first;
    unsigned long active = s->build[s->active - 1].record.manifest.sequence;

    /* An unfinished install, upgrade or removal: the journal's recovery,
     * not the checks, decides. A recorded removal phase is a removal. The
     * side of an upgrade is read from ActiveBuild itself (s->active): a
     * staged build newer than it is before the commit point; an earlier
     * build still recorded, or a rename still queued, after it. */
    if (s->boot_phase)
        return WKWDFX_STATUS_PENDING_REMOVAL;
    for (i = 0; i < OWN_SLOTS; ++i)
        if (s->build[i].id[0] && s->build[i].record.manifest.sequence > active)
            return WKWDFX_STATUS_PENDING_UPGRADE;
    if (s->queued)
        return WKWDFX_STATUS_PENDING_UPGRADE_AFTER;
    /* The first record stays after its build retires (it owns the shared
     * registration): its build is earlier until its retirement finished. */
    for (i = 0; i < OWN_SLOTS; ++i)
        if (own_slot_earlier(s, i, active))
            return WKWDFX_STATUS_PENDING_UPGRADE_AFTER;
    /* The first install's shared values, as an upgrade checks them: the
     * service registrations, the private library's and KitRoot (the
     * selection, Route and ActiveBuild, is the route command's). */
    n = own_values(&s->build[0].record, values, s->build[0].key, s->ntroot, s->owner,
                   s->build[0].id, SERVICE_BOOT_START, SERVICE_DEMAND_START);
    first = own_build_count(&s->build[0].record);
    if (!own_values_match(values + first, n - first - 1 - OWN_ROUTE_VALUES(&s->build[0].record), 0))
        return WKWDFX_STATUS_DAMAGED;
    for (i = 0; i < OWN_SLOTS; ++i) {
        OwnBuild *b = &s->build[i];

        if (!b->id[0] || (!i && b->record.manifest.sequence < active && !own_slot_earlier(s, 0, active)))
            continue;
        n = own_build_values(s, b, values);
        if (!own_values_match(values, n, 0) ||
            !own_verified(&b->record, i, b->folder, s->kmdf, WKWDFX_FILE_COUNT)) {
            printf("Own KMDF build %s does not match its registration.\n", b->id);
            return WKWDFX_STATUS_DAMAGED;
        }
    }
    if (s->build[0].record.owner &&
        (!s->installed[0] || (s->build[0].record.manifest.sizes[WKWDFX_OWN_PUBLISHER] && !s->installed[1]))) {
        printf("An installed KMDF service image does not match any recorded build.\n");
        return WKWDFX_STATUS_DAMAGED;
    }
    return WKWDFX_OK;
}

int WkclaimWinStatusOwn(const char *root)
{
    OwnRecord r;
    OwnState s;
    HKEY key;
    char kit[WKCLAIM_PATH], route[16], active[WKWDFX_OWN_ID_SIZE], pending[16];
    const char *owner = "none";
    enum WkclaimBootPhase phase = WKCLAIM_BOOT_UNRECORDED;
    LONG status;
    int rc, journal = 0;

    if (claim_test || !root_copy(kit, root) || kit[1] != ':')
        return WKWDFX_USAGE;
    rc = own_journal(0, 0, 0, &key);
    if (rc != WKWDFX_OK)
        return rc;
    status = key ? own_record_get(key, &r) : ERROR_FILE_NOT_FOUND;
    if (key && own_boot_phase(key, &phase) != ERROR_SUCCESS)
        status = ERROR_INVALID_DATA;
    if (key)
        RegCloseKey(key);
    if (status == ERROR_FILE_NOT_FOUND) {
        journal = phase != WKCLAIM_BOOT_UNRECORDED;
        /* A removal's last steps, or an installation this ledger does not
         * record (another kit's, or one laid without WKWDFX). */
        if (journal)
            rc = WKWDFX_STATUS_PENDING_REMOVAL;
        else if (!own_key_absent(OWN_BUILDS) || !own_key_absent(OWN_SERVICE) ||
                 own_read_string(OWN_CONTROL, "ActiveBuild", active, sizeof(active)) !=
                 ERROR_FILE_NOT_FOUND) {
            owner = "unrecorded";
            rc = WKWDFX_OWNERSHIP;
        } else
            rc = WKWDFX_STATUS_ABSENT;
    } else if (status != ERROR_SUCCESS || strlen(r.root) < 3 || r.root[1] != ':') {
        /* A ledger newer than this helper, or one that names no folder, is
         * nobody's: Setup lets its own record go only for another kit's. */
        rc = WKWDFX_STATUS_DAMAGED;
    } else if (!WkwdfxEqual(r.root, kit)) {
        owner = r.root;
        rc = WKWDFX_OWNERSHIP;
    } else {
        owner = r.root;
        rc = own_read_state(kit, &s, 1);
        if (rc == WKWDFX_JOURNAL)
            return rc;
        if (rc != WKWDFX_OK) {
            rc = WKWDFX_STATUS_DAMAGED;
        } else {
            /* The phase classifier every retry asks too. */
            enum OwnPhase phase;
            int fits = own_phase(&s, &phase, 1);

            rc = own_phase_code(phase, fits);
            journal = phase != OWN_PHASE_INSTALLED && phase != OWN_PHASE_YIELDED &&
                      phase != OWN_PHASE_MALFORMED;
            printf("Journal phase: %s%s\n", own_phase_names[phase], fits ? "" : " (survivors do not fit)");
        }
    }
    status = own_read_string(OWN_CONTROL, "Route", route, sizeof(route));
    if (status == ERROR_FILE_NOT_FOUND)
        strcpy(route, "none");
    else if (status != ERROR_SUCCESS)
        strcpy(route, "unreadable");
    status = own_read_string(OWN_CONTROL, "ActiveBuild", active, sizeof(active));
    if (status == ERROR_FILE_NOT_FOUND)
        strcpy(active, "none");
    else if (status != ERROR_SUCCESS)
        strcpy(active, "unreadable");
    status = own_read_string(OWN_CONTROL, "PendingRoute", pending, sizeof(pending));
    if (status == ERROR_FILE_NOT_FOUND)
        strcpy(pending, "none");
    else if (status != ERROR_SUCCESS)
        strcpy(pending, "unreadable");
    printf("Own KMDF installation: %s\n"
           "Installation owner: %s\n"
           "Selected route: %s\n"
           "Pending route: %s\n"
           "Active build: %s\n"
           "Journal pending: %s\n",
           own_status_name(rc), owner, route, pending, active, journal ? "yes" : "no");
    return rc;
}
