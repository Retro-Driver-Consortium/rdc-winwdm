/* The deletion of a recorded file (hostctl_record_win.h, recDeleteDisk) over
 * one file in memory. hostctl_delete_test.py builds it.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

typedef int LONG;
typedef unsigned int DWORD, ULONG;
typedef unsigned char BYTE;
typedef void *HANDLE;
#define WINAPI
#define GENERIC_READ 0x80000000U
#define DELETE 0x10000U
#define FILE_SHARE_READ 1
#define OPEN_EXISTING 3
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define ERROR_FILE_NOT_FOUND 2
#define FILE_ATTRIBUTE_READONLY 1
#define FILE_ATTRIBUTE_HIDDEN 2
#define FILE_ATTRIBUTE_NORMAL 0x80
#define REC_HASH 65

static int there, refuse, blind;        /* blind: its attributes cannot be read */
static DWORD attributes;
static HANDLE CreateFile(const char *n, DWORD a, DWORD b, void *c, DWORD d, DWORD e, HANDLE f)
{ (void)n; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return there ? &there : INVALID_HANDLE_VALUE; }
static int CloseHandle(HANDLE h) { (void)h; return 1; }
static DWORD GetLastError(void) { return ERROR_FILE_NOT_FOUND; }
static DWORD GetFileAttributes(const char *n) { (void)n; return blind ? 0xFFFFFFFF : attributes; }
static int SetFileAttributes(const char *n, DWORD a) { (void)n; attributes = a; return 1; }
static HANDLE GetModuleHandle(const char *n) { (void)n; return &there; }
/* As NT does it: a read-only file is refused. */
static LONG setInformation(HANDLE h, void *status, void *data, ULONG size, ULONG kind)
{
    (void)h; (void)status;
    if (refuse || (attributes & FILE_ATTRIBUTE_READONLY) || size != 1 || kind != 13 || !*(BYTE *)data) return -1;
    there = 0;
    return 0;
}
typedef LONG (*SETTER)(HANDLE, void *, void *, ULONG, ULONG);
static SETTER GetProcAddress(HANDLE m, const char *n) { (void)m; return strcmp(n, "NtSetInformationFile") ? NULL : setInformation; }
static int recHashOpen(HANDLE h, unsigned long *size, char *hash) { (void)h; *size = 1; strcpy(hash, "recorded"); return 1; }

#include "hostctl_delete_under_test.h"

int main(void)
{
    static const DWORD kinds[] = { FILE_ATTRIBUTE_NORMAL, FILE_ATTRIBUTE_HIDDEN, FILE_ATTRIBUTE_READONLY, FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN };
    int i, checks = 0, failures = 0;
#define CHECK(ok, what) (++checks, (ok) ? 0 : (++failures, printf("FAIL: %s\n", what)))
    for (i = 0; i < 16; ++i) {
        int result, stays;
        there = 1;
        attributes = kinds[i & 3];
        refuse = (i >> 2) & 1;
        blind = i >> 3;
        stays = refuse || (attributes & FILE_ATTRIBUTE_READONLY);
        result = recDeleteDisk("FILE", "recorded");
        CHECK(result == (stays ? -1 : 1) && there == !!stays, "a read-only or refused file is left, another goes");
        CHECK(attributes == kinds[i & 3], "the attributes stay as they were");
    }
    there = 1;
    refuse = blind = 0;
    attributes = FILE_ATTRIBUTE_NORMAL;
    CHECK(recDeleteDisk("FILE", "another") == 0 && there, "another content stays");
    there = 0;
    CHECK(recDeleteDisk("FILE", "recorded") == 1, "one that is gone is gone");
    printf("%s: hostctl_delete_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
