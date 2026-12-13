/*
 * The Win32 callbacks of RDC INF Converter's core (design record
 * 0111, sections 2 and 3). Every entry point used here is one that Windows
 * NT 3.1 and Windows 95 retail export; a newer one (GetVersionExA,
 * RtlGetVersion, IsWow64Process, the WOW64 redirection calls,
 * GetFinalPathNameByHandleA, the language calls) is looked up at run time
 * and the code falls back without it.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <limits.h>
#include "wkrt.h"
#include "infconv_win.h"

#define PATH_CAP (MAX_PATH + 1)
#define LONG_CAP (2 * MAX_PATH + 2)
#define REPARSE_BIT 0x00000400UL
#define OPEN_REPARSE 0x00200000UL
#define BACKUP_SEMANTICS 0x02000000UL
#define GET_REPARSE_POINT 0x000900A8UL
#define TAG_MOUNT_POINT 0xA0000003UL
#define TAG_SYMLINK 0xA000000CUL
/* A reparse tag with this bit names another file (a link or junction);
 * without it (a cloud or deduplicated file) the object is itself. */
#define TAG_NAME_SURROGATE 0x20000000UL
#define LIST_DIRECTORY 0x0001UL
#define SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | 4 /* FILE_SHARE_DELETE */)

typedef BOOL (WINAPI *GetVersionExFn)(OSVERSIONINFOA *);
typedef LONG (WINAPI *RtlGetVersionFn)(OSVERSIONINFOEXW *);
typedef BOOL (WINAPI *IsWow64Fn)(HANDLE, BOOL *);
typedef BOOL (WINAPI *RedirectOffFn)(void **);
typedef BOOL (WINAPI *RedirectOnFn)(void *);
typedef DWORD (WINAPI *FinalPathFn)(HANDLE, LPSTR, DWORD, DWORD);
typedef WORD (WINAPI *LanguageFn)(void);
typedef HMODULE (WINAPI *LoadLibraryFn)(LPCSTR);
typedef BOOL (WINAPI *FreeLibraryFn)(HMODULE);
typedef LONG (WINAPI *RegOpenFn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *RegEnumFn)(HKEY, DWORD, LPSTR, DWORD);
typedef LONG (WINAPI *RegQueryFn)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *RegCloseFn)(HKEY);

static FARPROC kernel(const char *name)
{
    HMODULE k = GetModuleHandleA("kernel32.dll");
    return k ? GetProcAddress(k, name) : NULL;
}

/* The core passes '/' or '\'; Windows 95's file calls want '\'. */
static int native(const char *path, char *out, size_t cap)
{
    size_t n = strlen(path), i;
    if (!n || n >= cap)
        return 0;
    for (i = 0; i <= n; ++i)
        out[i] = path[i] == '/' ? '\\' : path[i];
    return 1;
}

static int missing_error(DWORD e)
{
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

int InfConvWinExists(const char *path)
{
    char p[PATH_CAP];
    if (!native(path, p, sizeof(p)))
        return -1;
    if (GetFileAttributesA(p) != 0xFFFFFFFFUL)
        return 1;
    return missing_error(GetLastError()) ? 0 : -1;
}

/* 1 file, 0 absent, -1 error. With no data pointer check only existence. */
static int read_whole(const char *p, unsigned char **data, size_t *size)
{
    HANDLE h;
    DWORD attr = GetFileAttributesA(p), high = 0, low, got;
    unsigned char *buf;
    size_t done = 0;
    if (attr == 0xFFFFFFFFUL)
        return missing_error(GetLastError()) ? 0 : -1;
    if (attr & FILE_ATTRIBUTE_DIRECTORY)
        return data ? -1 : 0;
    if (!data)
        return 1;
    h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return missing_error(GetLastError()) ? 0 : -1;
    low = GetFileSize(h, &high);
    if ((low == 0xFFFFFFFFUL && GetLastError() != NO_ERROR) || high || low > 0x7FFFFFFFUL) {
        CloseHandle(h);
        return -1;
    }
    buf = malloc(low ? low : 1);
    if (!buf) {
        CloseHandle(h);
        return -1;
    }
    while (done < low) {
        if (!ReadFile(h, buf + done, low - (DWORD)done, &got, NULL) || !got) {
            free(buf);
            CloseHandle(h);
            return -1;
        }
        done += got;
    }
    CloseHandle(h);
    *data = buf;
    *size = low;
    return 1;
}

static int read_file(void *ctx, const char *path, const unsigned char **data, size_t *size)
{
    char p[PATH_CAP];
    unsigned char *buf = NULL;
    int rc;
    (void)ctx;
    if (!native(path, p, sizeof(p)))
        return -1;
    rc = read_whole(p, &buf, size);
    if (rc == 1)
        *data = buf;
    return rc;
}

static void release_file(void *ctx, const unsigned char *data)
{
    (void)ctx;
    free((void *)data);
}

static int write_file(void *ctx, const char *path, const void *data, size_t size)
{
    char p[PATH_CAP];
    const unsigned char *b = data;
    HANDLE h;
    DWORD got, part;
    (void)ctx;
    if (!native(path, p, sizeof(p)))
        return 0;
    /* CREATE_NEW: never over an existing file. */
    h = CreateFileA(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    while (size) {
        part = size > 0x10000UL ? 0x10000UL : (DWORD)size;
        if (!WriteFile(h, b, part, &got, NULL) || got != part) {
            CloseHandle(h);
            DeleteFileA(p);
            return 0;
        }
        b += part;
        size -= part;
    }
    if (!CloseHandle(h)) {
        DeleteFileA(p);
        return 0;
    }
    return 1;
}

static int list_folder(void *ctx, const char *path, InfConvVisit visit, void *arg)
{
    char p[PATH_CAP];
    const char *name;
    WIN32_FIND_DATAA fd;
    HANDLE h;
    size_t n;
    int ok = 1;
    (void)ctx;
    if (!native(path, p, sizeof(p) - 2))
        return 0;
    n = strlen(p);
    if (p[n - 1] != '\\')
        p[n++] = '\\';
    p[n++] = '*';
    p[n] = 0;
    h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    do {
        name = fd.cFileName;
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        /* A long name the ANSI code page cannot hold: its 8.3 name works. */
        if (strchr(name, '?') && fd.cAlternateFileName[0])
            name = fd.cAlternateFileName;
        if (!visit(arg, name, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)) {
            ok = 0;
            break;
        }
    } while (FindNextFileA(h, &fd));
    if (ok && GetLastError() != ERROR_NO_MORE_FILES)
        ok = 0;
    FindClose(h);
    return ok;
}

static int make_folder(void *ctx, const char *path)
{
    char p[PATH_CAP];
    (void)ctx;
    return native(path, p, sizeof(p)) && CreateDirectoryA(p, NULL);
}

static int exists_path(void *ctx, const char *path)
{
    (void)ctx;
    return InfConvWinExists(path);
}

static int remove_path(void *ctx, const char *path, int folder)
{
    char p[PATH_CAP];
    (void)ctx;
    if (!native(path, p, sizeof(p)))
        return 0;
    return folder ? RemoveDirectoryA(p) != 0 : DeleteFileA(p) != 0;
}

/* The length of the root of a full path: "X:\" or "\\server\share\". */
static size_t root_length(const char *p)
{
    size_t i;
    int parts = 0;
    if (p[0] && p[1] == ':' && p[2] == '\\')
        return 3;
    if (p[0] != '\\' || p[1] != '\\')
        return 0;
    for (i = 2; p[i]; ++i)
        if (p[i] == '\\' && ++parts == 2)
            return i + 1;
    return 0;
}

/* Writes the target of the reparse point at path, a full DOS path, into
 * out: 1 written; 0 the reparse point names no other file (its tag is not
 * a name surrogate), so the path stands as it is; -1 an alias that cannot
 * be followed (unreadable, another surrogate kind, or a target with no
 * drive or UNC name), which the caller must not treat as resolved. */
static int reparse_target(const char *path, char *out, size_t cap)
{
    static unsigned char buf[16384];
    char target[LONG_CAP], joined[LONG_CAP], *part;
    const unsigned char *names;
    unsigned off, len, flags = 0;
    unsigned long tag;
    DWORD got;
    HANDLE h;
    int n, at;
    h = CreateFileA(path, 0, SHARE_ALL, NULL, OPEN_EXISTING, BACKUP_SEMANTICS | OPEN_REPARSE, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    n = DeviceIoControl(h, GET_REPARSE_POINT, NULL, 0, buf, sizeof(buf), &got, NULL);
    CloseHandle(h);
    if (!n || got < 8)
        return -1;
    tag = buf[0] | (unsigned long)buf[1] << 8 | (unsigned long)buf[2] << 16 | (unsigned long)buf[3] << 24;
    if (!(tag & TAG_NAME_SURROGATE))
        return 0;
    if (got < 16)
        return -1;
    off = buf[8] | buf[9] << 8;
    len = buf[10] | buf[11] << 8;
    if (tag == TAG_MOUNT_POINT) {
        names = buf + 16;
    } else if (tag == TAG_SYMLINK && got >= 20) {
        flags = buf[16];
        names = buf + 20;
    } else {
        return -1;
    }
    if ((size_t)(names - buf) + off + len > got || len / 2 >= sizeof(target))
        return -1;
    n = WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)(names + off), (int)(len / 2),
                            target, (int)sizeof(target) - 1, NULL, NULL);
    if (n <= 0)
        return -1;
    target[n] = 0;
    at = 0;
    if (!strncmp(target, "\\??\\UNC\\", 8)) {
        target[6] = '\\';
        at = 6;
    } else if (!strncmp(target, "\\??\\", 4)) {
        at = 4;
    }
    if (flags & 1) {
        /* A relative link: from the folder that holds it. */
        if (strlen(path) + strlen(target) + 2 > sizeof(joined))
            return -1;
        strcpy(joined, path);
        part = strrchr(joined, '\\');
        if (!part)
            return -1;
        strcpy(part + 1, target + at);
    } else {
        strcpy(joined, target + at);
    }
    got = GetFullPathNameA(joined, (DWORD)cap, out, &part);
    return got && got < cap && root_length(out) != 0 ? 1 : -1;
}

/* Resolves the existing part of a full path: long names in place of 8.3
 * names, and junctions and links followed. 1 resolved; 0 an existing part
 * could not be resolved. The core takes the result as the place a path
 * really is, so a path whose aliases are not all followed must fail (the
 * spelling given could lie inside the driver folder), not stand as given.
 * Only the part that does not exist yet is kept as given. */
static int resolve(char *p, size_t cap, int depth)
{
    FinalPathFn final = (FinalPathFn)kernel("GetFinalPathNameByHandleA");
    char cur[LONG_CAP], rest[LONG_CAP], name[PATH_CAP], target[LONG_CAP];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    DWORD attr, n;
    size_t root = root_length(p), end, cut, i;
    int rc;
    if (!root || depth > 32)
        return 0;
    if (p[1] == ':' && p[0] >= 'a' && p[0] <= 'z')
        p[0] = (char)(p[0] - 'a' + 'A');
    if (final) {
        /* Vista and later: the longest existing part, as the system names it. */
        strcpy(cur, p);
        end = strlen(cur);
        while (GetFileAttributesA(cur) == 0xFFFFFFFFUL) {
            if (!missing_error(GetLastError()))
                return 0;
            while (end > root && cur[end - 1] != '\\')
                --end;
            if (end <= root)
                return 1; /* nothing under the root exists: nothing to follow */
            cur[--end] = 0;
        }
        if (end <= root)
            return 1;
        h = CreateFileA(cur, 0, SHARE_ALL, NULL, OPEN_EXISTING, BACKUP_SEMANTICS, NULL);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        n = final(h, target, sizeof(target), 0);
        CloseHandle(h);
        if (!n || n >= sizeof(target))
            return 0;
        if (!strncmp(target, "\\\\?\\UNC\\", 8)) {
            memmove(target + 2, target + 8, strlen(target + 8) + 1);
        } else if (!strncmp(target, "\\\\?\\", 4) && target[5] == ':') {
            memmove(target, target + 4, strlen(target + 4) + 1);
        } else {
            return 0; /* a volume with no drive letter: no DOS name to compare */
        }
        if (strlen(target) + strlen(p + end) + 1 > cap)
            return 0;
        strcat(target, p + end);
        strcpy(p, target);
        return 1;
    }
    /* Earlier systems: walk the parts. */
    memcpy(cur, p, root);
    cur[root] = 0;
    strcpy(rest, p + root);
    i = 0;
    while (rest[i]) {
        end = i;
        while (rest[end] && rest[end] != '\\')
            ++end;
        if (end - i >= sizeof(name) || strlen(cur) + (end - i) + 2 > sizeof(cur))
            return 0;
        memcpy(name, rest + i, end - i);
        name[end - i] = 0;
        if (strchr(name, '*') || strchr(name, '?'))
            return 0;
        if (cur[strlen(cur) - 1] != '\\')
            strcat(cur, "\\");
        strcat(cur, name);
        attr = GetFileAttributesA(cur);
        if (attr == 0xFFFFFFFFUL) {
            if (!missing_error(GetLastError()))
                return 0;
            /* The rest does not exist: kept as given. */
            if (strlen(cur) + strlen(rest + end) + 1 > cap)
                return 0;
            strcat(cur, rest + end);
            strcpy(p, cur);
            return 1;
        }
        if (attr & REPARSE_BIT) {
            rc = reparse_target(cur, target, sizeof(target));
            if (rc < 0)
                return 0;
            if (rc > 0) {
                if (strlen(target) + strlen(rest + end) + 1 > cap)
                    return 0;
                strcat(target, rest + end);
                strcpy(p, target);
                return resolve(p, cap, depth + 1);
            }
        }
        h = FindFirstFileA(cur, &fd);
        if (h == INVALID_HANDLE_VALUE)
            return 0;
        FindClose(h);
        if (!strchr(fd.cFileName, '?')) {
            cut = strlen(cur) - strlen(name);
            if (cut + strlen(fd.cFileName) + 1 > sizeof(cur))
                return 0;
            strcpy(cur + cut, fd.cFileName);
        }
        i = rest[end] ? end + 1 : end;
    }
    if (strlen(cur) + 1 > cap)
        return 0;
    strcpy(p, cur);
    return 1;
}

static char *absolute_path(void *ctx, const char *path)
{
    char in[PATH_CAP], full[LONG_CAP], *part, *out;
    DWORD n;
    (void)ctx;
    if (!native(path, in, sizeof(in)))
        return NULL;
    n = GetFullPathNameA(in, (DWORD)sizeof(full), full, &part);
    if (!n || n >= sizeof(full) || !resolve(full, sizeof(full), 0))
        return NULL;
    out = malloc(strlen(full) + 1);
    if (out)
        strcpy(out, full);
    return out;
}

/* P8: hold a folder of the output. On NT the folder is opened with list
 * access and without FILE_SHARE_DELETE, so while the handle is open no one
 * can rename or delete it, nor rename a folder above it, and its name
 * cannot be re-bound to a link; its attributes, read by name after the
 * open, are therefore those of the folder held. On 2000 and later the open
 * does not follow a link (FILE_FLAG_OPEN_REPARSE_POINT), so a link shows
 * as a reparse point and is refused; NT 3.x and 4.0 have no links and do
 * not know that flag. Windows 95, 98 and Me open no folder handles and
 * have no links: the attribute check is all there is to do. */
static int pin_folder(void *ctx, const char *path)
{
    InfConvWin *w = ctx;
    char p[PATH_CAP];
    DWORD v = GetVersion(), attr;
    HANDLE h;
    void **grown;
    unsigned cap;
    if (!native(path, p, sizeof(p)))
        return -1;
    attr = GetFileAttributesA(p);
    if (attr == 0xFFFFFFFFUL)
        return -1;
    if (!(attr & FILE_ATTRIBUTE_DIRECTORY) || (attr & REPARSE_BIT))
        return 0;
    if (v & 0x80000000UL)
        return 1;
    if (w->pin_count == w->pin_cap) {
        cap = w->pin_cap ? 2 * w->pin_cap : 16;
        if (cap < w->pin_cap || cap > UINT_MAX / sizeof(*grown))
            return -1;
        /* The run time has no realloc. */
        grown = malloc(cap * sizeof(*grown));
        if (!grown)
            return -1;
        if (w->pin_count)
            memcpy(grown, w->pins, w->pin_count * sizeof(*grown));
        free(w->pins);
        w->pins = grown;
        w->pin_cap = cap;
    }
    h = CreateFileA(p, LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                    OPEN_EXISTING,
                    BACKUP_SEMANTICS | (LOBYTE(LOWORD(v)) >= 5 ? OPEN_REPARSE : 0), NULL);
    if (h == INVALID_HANDLE_VALUE)
        return -1;
    w->pins[w->pin_count++] = h;
    attr = GetFileAttributesA(p);
    if (attr == 0xFFFFFFFFUL)
        return -1;
    return (attr & FILE_ATTRIBUTE_DIRECTORY) && !(attr & REPARSE_BIT);
}

static void unpin_folders(void *ctx)
{
    InfConvWin *w = ctx;
    while (w->pin_count)
        CloseHandle(w->pins[--w->pin_count]);
}

static const char *detect(InfConvWin *w, int *x64, unsigned long *build)
{
    DWORD v = GetVersion();
    unsigned major = LOBYTE(LOWORD(v)), minor = HIBYTE(LOWORD(v));
    int nt = !(v & 0x80000000UL), server = 0;
    GetVersionExFn get = (GetVersionExFn)kernel("GetVersionExA");
    RtlGetVersionFn rtl;
    IsWow64Fn wow = (IsWow64Fn)kernel("IsWow64Process");
    HMODULE ntdll;
    OSVERSIONINFOEXA ex;
    OSVERSIONINFOEXW exw;
    BOOL wow64 = FALSE;
    *x64 = 0;
    *build = nt ? (HIWORD(v) & 0x7FFF) : 0;
    if (get) {
        memset(&ex, 0, sizeof(ex));
        ex.dwOSVersionInfoSize = sizeof(ex);
        if (!get((OSVERSIONINFOA *)&ex)) {
            memset(&ex, 0, sizeof(ex));
            ex.dwOSVersionInfoSize = sizeof(OSVERSIONINFOA);
            if (!get((OSVERSIONINFOA *)&ex))
                ex.dwOSVersionInfoSize = 0;
        } else {
            server = ex.wProductType > VER_NT_WORKSTATION;
        }
        if (ex.dwOSVersionInfoSize) {
            if (ex.dwPlatformId == VER_PLATFORM_WIN32s)
                return NULL;
            major = (unsigned)ex.dwMajorVersion;
            minor = (unsigned)ex.dwMinorVersion;
            *build = nt ? ex.dwBuildNumber : LOWORD(ex.dwBuildNumber);
            ex.szCSDVersion[sizeof(ex.szCSDVersion) - 1] = 0;
            if (strlen(ex.szCSDVersion) < sizeof(w->extra))
                strcpy(w->extra, ex.szCSDVersion);
        }
    }
    if (!nt && major < 4)
        return NULL; /* Win32s */
    /* GetVersionExA reports 6.2 from 8 on to a program with no manifest. */
    if (nt && (major > 6 || (major == 6 && minor >= 2))) {
        ntdll = GetModuleHandleA("ntdll.dll");
        rtl = ntdll ? (RtlGetVersionFn)GetProcAddress(ntdll, "RtlGetVersion") : NULL;
        memset(&exw, 0, sizeof(exw));
        exw.dwOSVersionInfoSize = sizeof(exw);
        if (rtl && rtl(&exw) == 0) {
            major = (unsigned)exw.dwMajorVersion;
            minor = (unsigned)exw.dwMinorVersion;
            *build = exw.dwBuildNumber;
            server = exw.wProductType > VER_NT_WORKSTATION;
        }
    }
    if (nt && wow && wow(GetCurrentProcess(), &wow64) && wow64)
        *x64 = 1;
    w->major = major;
    w->minor = minor;
    w->platform = nt ? 2 : 1;
    if (!nt) {
        if (major == 4 && minor == 0)
            return "w95";
        if (major == 4 && minor == 10)
            return *build >= 2222 ? "w98se" : "w98";
        if (major == 4 && minor == 90)
            return "me";
        return NULL;
    }
    switch (major) {
    case 3:
        return minor == 10 ? "nt31" : minor == 50 ? "nt35" : minor == 51 ? "nt351" : NULL;
    case 4:
        return "nt4";
    case 5:
        if (minor == 0)
            return "w2k";
        if (minor == 1)
            return "xp";
        /* 5.2: XP x64 is a workstation; Server 2003 x86 and x64 are not. */
        return *x64 && !server ? "xp" : "ws03";
    case 6:
        return minor == 0 ? "vista" : minor == 1 ? "w7" : minor == 2 ? "w8" : "w81";
    default:
        return major > 6 ? "w10" : NULL;
    }
}

const char *InfConvWinSystem(InfConvWin *w, int *x64, unsigned long *build)
{
    if (!w->detected) {
        w->system = detect(w, &w->x64, &w->build);
        w->detected = 1;
    }
    *x64 = w->x64;
    *build = w->build;
    return w->system;
}

static const char *system_id(void *ctx, int *x64, unsigned long *build)
{
    return InfConvWinSystem(ctx, x64, build);
}

static unsigned long rd32(const unsigned char *p)
{
    return p[0] | (unsigned long)p[1] << 8 | (unsigned long)p[2] << 16 | (unsigned long)p[3] << 24;
}

static unsigned rd16(const unsigned char *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

/* The file offset of an RVA with need bytes behind it, or 0. */
static size_t rva_offset(const unsigned char *d, size_t n, size_t sections, unsigned count,
                         unsigned long rva, size_t need)
{
    unsigned i;
    unsigned long va, raw, rawsize;
    const unsigned char *s;
    for (i = 0; i < count; ++i) {
        if (sections + (size_t)(i + 1) * 40 > n)
            return 0;
        s = d + sections + (size_t)i * 40;
        va = rd32(s + 12);
        rawsize = rd32(s + 16);
        raw = rd32(s + 20);
        if (rva >= va && rva - va < rawsize) {
            if (raw > n || rva - va > n - raw || need > n - raw - (rva - va))
                return 0;
            return raw + (rva - va);
        }
    }
    return 0;
}

/* 1 exported, 0 not exported, -1 not a readable PE image. */
static int pe_exports(const unsigned char *d, size_t n, const char *name)
{
    size_t pe, opt, dirs, sections, e, funcs, names, at;
    unsigned count, magic, i;
    unsigned long base, nfunc, nnames, ord, rva;
    const char *s;
    if (n < 64 || d[0] != 'M' || d[1] != 'Z')
        return -1;
    pe = rd32(d + 0x3C);
    if (pe > n - 24 || memcmp(d + pe, "PE\0\0", 4))
        return -1;
    count = rd16(d + pe + 6);
    opt = pe + 24;
    if (opt + 2 > n)
        return -1;
    magic = rd16(d + opt);
    dirs = opt + (magic == 0x20B ? 112 : magic == 0x10B ? 96 : 0);
    if (dirs == opt || dirs + 8 > n)
        return -1;
    sections = opt + rd16(d + pe + 20);
    if (rd32(d + dirs - 4) < 1)
        return 0;
    rva = rd32(d + dirs);
    if (!rva)
        return 0;
    e = rva_offset(d, n, sections, count, rva, 40);
    if (!e)
        return -1;
    base = rd32(d + e + 16);
    nfunc = rd32(d + e + 20);
    nnames = rd32(d + e + 24);
    if (*name == '#') {
        ord = strtoul(name + 1, NULL, 10);
        if (ord < base || ord - base >= nfunc)
            return 0;
        funcs = rva_offset(d, n, sections, count, rd32(d + e + 28) + (ord - base) * 4, 4);
        return funcs ? rd32(d + funcs) != 0 : -1;
    }
    if (nnames > n / 4)
        return -1;
    names = nnames ? rva_offset(d, n, sections, count, rd32(d + e + 32), (size_t)nnames * 4) : 0;
    if (nnames && !names)
        return -1;
    for (i = 0; i < nnames; ++i) {
        at = rva_offset(d, n, sections, count, rd32(d + names + (size_t)i * 4), 1);
        if (!at)
            continue;
        s = (const char *)d + at;
        if (memchr(s, 0, n - at) && !strcmp(s, name))
            return 1;
    }
    return 0;
}

/* The running system's file of a module: ntoskrnl.exe and hal.dll in
 * System32, the rest in System32\drivers. A 32-bit process on x64 reads
 * the real System32 through Sysnative or with redirection turned off. */
static int module_file(InfConvWin *w, const char *module, int drivers_only,
                       unsigned char **data, size_t *size)
{
    char dir[PATH_CAP], path[PATH_CAP];
    const char *sub;
    UINT n;
    void *old = NULL;
    RedirectOffFn off;
    RedirectOnFn on;
    int rc, redirect = 0;
    if (!*module || strchr(module, '\\') || strchr(module, '/') || strchr(module, ':') ||
        strlen(module) > 64)
        return -1;
    sub = !drivers_only && (!stricmp(module, "ntoskrnl.exe") || !stricmp(module, "hal.dll")) ?
          "" : "drivers\\";
    if (w->x64) {
        n = GetWindowsDirectoryA(dir, sizeof(dir) - 12);
        if (!n || n >= sizeof(dir) - 12)
            return -1;
        if (dir[n - 1] != '\\')
            dir[n++] = '\\';
        strcpy(dir + n, "Sysnative");
        if (InfConvWinExists(dir) != 1)
            redirect = 1;
    }
    if (!w->x64 || redirect) {
        n = GetSystemDirectoryA(dir, sizeof(dir));
        if (!n || n >= sizeof(dir))
            return -1;
    }
    if (strlen(dir) + strlen(sub) + strlen(module) + 2 > sizeof(path))
        return -1;
    sprintf(path, "%s\\%s%s", dir, sub, module);
    off = redirect ? (RedirectOffFn)kernel("Wow64DisableWow64FsRedirection") : NULL;
    on = redirect ? (RedirectOnFn)kernel("Wow64RevertWow64FsRedirection") : NULL;
    if (redirect && (!off || !on || !off(&old)))
        return -1;
    rc = read_whole(path, data, size);
    if (redirect)
        on(old);
    return rc;
}

static int driver_file(void *ctx, const char *leaf, const unsigned char **data, size_t *size)
{
    unsigned char *buf = NULL;
    int rc = module_file(ctx, leaf, 1, data ? &buf : NULL, size);
    if (rc == 1 && data)
        *data = buf;
    return rc;
}

/* ImagePath may be relative, rooted or quoted. Only the leaf matters. */
static int service_image(RegQueryFn query, HKEY key, const char *leaf)
{
    char *image, *start, *end, *p;
    DWORD type, size = 0;
    LONG rc;
    int result = -1;
    rc = query(key, "ImagePath", NULL, &type, NULL, &size);
    if (rc == ERROR_FILE_NOT_FOUND)
        return 0;
    if (rc != ERROR_SUCCESS)
        return -1;
    if (type != REG_SZ && type != REG_EXPAND_SZ)
        return 0;
    if (size == UINT_MAX || !(image = malloc((size_t)size + 1)))
        return -1;
    rc = query(key, "ImagePath", NULL, &type, (LPBYTE)image, &size);
    if (rc == ERROR_FILE_NOT_FOUND)
        result = 0;
    else if (rc == ERROR_SUCCESS) {
        image[size] = 0;
        start = image;
        while (*start == ' ' || *start == '\t')
            ++start;
        end = start + strlen(start);
        if (*start == '"') {
            ++start;
            p = strchr(start, '"');
            if (p)
                end = p;
        }
        while (end > start && (end[-1] == ' ' || end[-1] == '\t'))
            --end;
        *end = 0;
        for (p = start; *p; ++p)
            if (*p == '\\' || *p == '/')
                start = p + 1;
        result = (type == REG_SZ || type == REG_EXPAND_SZ) && !stricmp(start, leaf);
    }
    free(image);
    return result;
}

static int image_user(void *ctx, const char *leaf, const char *service)
{
    /* The console program has no static library-loading imports. */
    LoadLibraryFn load = (LoadLibraryFn)kernel("LoadLibraryA");
    FreeLibraryFn unload = (FreeLibraryFn)kernel("FreeLibrary");
    HMODULE advapi;
    RegOpenFn reg_open;
    RegEnumFn enumerate;
    RegQueryFn query;
    RegCloseFn reg_close;
    HKEY root, key;
    char name[256];
    DWORD i;
    LONG rc;
    int result = -1;
    (void)ctx;
    if (!load || !unload || !(advapi = load("advapi32.dll")))
        return -1;
    reg_open = (RegOpenFn)GetProcAddress(advapi, "RegOpenKeyExA");
    enumerate = (RegEnumFn)GetProcAddress(advapi, "RegEnumKeyA");
    query = (RegQueryFn)GetProcAddress(advapi, "RegQueryValueExA");
    reg_close = (RegCloseFn)GetProcAddress(advapi, "RegCloseKey");
    if (!reg_open || !enumerate || !query || !reg_close ||
        reg_open(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services", 0,
             KEY_ENUMERATE_SUB_KEYS, &root) != ERROR_SUCCESS)
        goto done;
    for (i = 0; ; ++i) {
        rc = enumerate(root, i, name, sizeof(name));
        if (rc == ERROR_NO_MORE_ITEMS) {
            result = 0;
            break;
        }
        if (rc != ERROR_SUCCESS)
            break;
        if (!stricmp(name, service))
            continue;
        rc = reg_open(root, name, 0, KEY_QUERY_VALUE, &key);
        /* A key closed to this user names no converted service: those are
         * written by SetupAPI with the default service ACL. Skip it rather
         * than refuse every re-conversion on such a system. */
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_ACCESS_DENIED)
            continue;
        if (rc != ERROR_SUCCESS)
            break;
        rc = service_image(query, key, leaf);
        reg_close(key);
        if (rc) {
            result = (int)rc;
            break;
        }
    }
    reg_close(root);
done:
    unload(advapi);
    return result;
}

static int exports(void *ctx, const char *module, const char *name)
{
    InfConvWin *w = ctx;
    InfConvWinModule *m = NULL;
    unsigned i;
    for (i = 0; i < INFCONV_WIN_MODULES; ++i)
        if (w->modules[i].state && !stricmp(w->modules[i].name, module))
            m = &w->modules[i];
    if (!m) {
        if (strlen(module) >= sizeof(m->name))
            return -1;
        m = &w->modules[w->next_module++ % INFCONV_WIN_MODULES];
        free(m->data);
        memset(m, 0, sizeof(*m));
        strcpy(m->name, module);
        m->state = module_file(w, module, 0, &m->data, &m->size) == 1 ? 1 : -1;
    }
    return m->state == 1 ? pe_exports(m->data, m->size, name) : -1;
}

static int sysinfo(void *ctx, InfConvSystem *s)
{
    InfConvWin *w = ctx;
    LanguageFn user = (LanguageFn)kernel("GetUserDefaultLangID");
    int x64;
    unsigned long build;
    InfConvWinSystem(w, &x64, &build);
    memset(s, 0, sizeof(*s));
    s->major = w->major;
    s->minor = w->minor;
    s->build = build;
    s->platform = w->platform;
    s->language = user ? user() : 0;
    s->codepage = GetACP();
    s->x64 = x64;
    s->extra = w->extra[0] ? w->extra : NULL;
    return 1;
}

/* An INF in the running system's ANSI code page, to UTF-16. */
static int from_ansi(void *ctx, const char *s, size_t n, unsigned short *dst,
                     size_t cap, size_t *count)
{
    int got;
    (void)ctx;
    *count = 0;
    if (!n)
        return 1;
    if (n > INT_MAX / 2 || (dst && cap > INT_MAX))
        return 0;
    got = MultiByteToWideChar(CP_ACP, 0, s, (int)n, (WCHAR *)dst, dst ? (int)cap : 0);
    if (got <= 0)
        return 0;
    *count = (size_t)got;
    return 1;
}

static unsigned language(void *ctx)
{
    LanguageFn ui = (LanguageFn)kernel("GetUserDefaultUILanguage");
    LanguageFn sys = (LanguageFn)kernel("GetSystemDefaultLangID");
    WORD id = ui ? ui() : sys ? sys() : 0;
    (void)ctx;
    return id ? id : 0x0409;
}

/* UTF-16 to the ANSI code page. A character the code page has no exact
 * form for is a loss: the default character was used, or the result does
 * not convert back to the same text (Windows 95's conversion and the best
 * fit mappings of the NT systems are caught that way). */
static int to_ansi(void *ctx, const unsigned short *s, size_t n, char *dst,
                   size_t cap, size_t *size, int *loss)
{
    char local[1024], *tmp = local;
    WCHAR wide[512], *back = wide;
    BOOL used = FALSE;
    int bytes, got, again, ok = 0;
    (void)ctx;
    *size = 0;
    *loss = 0;
    if (!n)
        return 1;
    if (n > INT_MAX / 4)
        return 0;
    bytes = WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)s, (int)n, NULL, 0, NULL, NULL);
    if (bytes <= 0 || (dst && cap < (size_t)bytes))
        return 0;
    if ((size_t)bytes > sizeof(local))
        tmp = malloc((size_t)bytes);
    if (n > sizeof(wide) / sizeof(wide[0]))
        back = malloc(n * sizeof(WCHAR));
    if (tmp && back) {
        got = WideCharToMultiByte(CP_ACP, 0, (const WCHAR *)s, (int)n, tmp, bytes, NULL, &used);
        if (got == bytes) {
            again = MultiByteToWideChar(CP_ACP, 0, tmp, got, back, (int)n);
            *loss = used || again != (int)n || memcmp(back, s, n * sizeof(WCHAR)) != 0;
            if (dst)
                memcpy(dst, tmp, (size_t)got);
            *size = (size_t)got;
            ok = 1;
        }
    }
    if (tmp != local)
        free(tmp);
    if (back != wide)
        free(back);
    return ok;
}

static void output(void *ctx, const char *text)
{
    InfConvWin *w = ctx;
    if (w->print)
        w->print(w->print_arg, text);
}

void InfConvWinSetup(InfConvWin *w, InfConvIO *io,
                     void (*print)(void *, const char *), void *arg)
{
    memset(w, 0, sizeof(*w));
    memset(io, 0, sizeof(*io));
    w->print = print;
    w->print_arg = arg;
    io->context = w;
    io->read = read_file;
    io->release = release_file;
    io->write = write_file;
    io->list = list_folder;
    io->mkdir = make_folder;
    io->exists = exists_path;
    io->remove = remove_path;
    io->absolute = absolute_path;
    io->system = system_id;
    io->exports = exports;
    io->language = language;
    io->ansi = to_ansi;
    io->output = output;
    io->sysinfo = sysinfo;
    io->unicode = from_ansi;
    io->pin = pin_folder;
    io->unpin = unpin_folders;
    io->driver = driver_file;
    io->image_user = image_user;
}

void InfConvWinClose(InfConvWin *w)
{
    unsigned i;
    unpin_folders(w);
    free(w->pins);
    w->pins = NULL;
    w->pin_cap = 0;
    for (i = 0; i < INFCONV_WIN_MODULES; ++i) {
        free(w->modules[i].data);
        w->modules[i].data = NULL;
        w->modules[i].state = 0;
    }
}
