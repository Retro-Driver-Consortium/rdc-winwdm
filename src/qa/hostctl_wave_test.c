/* WDMWAVE.DLL in the system folder (hostctl.c, placeWaveDll) over a disk in
 * memory: whose file each name has is told by its content alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned long DWORD;
typedef void *HANDLE;
#define MAX_PATH 260
#define FALSE 0
#define MOVEFILE_REPLACE_EXISTING 1
#define MOVEFILE_DELAY_UNTIL_REBOOT 4
#define FILE_ATTRIBUTE_NORMAL 0x80
#define GENERIC_WRITE 0x40000000UL
#define OPEN_EXISTING 3
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define ERROR_FILE_NOT_FOUND 2
#define ERROR_ACCESS_DENIED 5
#define ERROR_FILE_EXISTS 80

static struct { char name[64], text[32]; } disk[128];
static DWORD error;
static int checks, failures, mapped, unread;
static const char *registered;  /* the value of an entry */
static void check(int ok, const char *what) { ++checks; if (!ok) { ++failures; printf("FAIL: %s\n", what); } }
static int same(const char *a, const char *b)
{
    for (; *a || *b; ++a, ++b) if ((*a | 32) != (*b | 32)) return 0;
    return 1;
}
#define stricmp(a, b) (!same(a, b))
static int strnicmp(const char *a, const char *b, size_t n)
{
    for (; n; ++a, ++b, --n) { if ((*a | 32) != (*b | 32)) return 1; if (!*a) break; }
    return 0;
}
static int at(const char *name) { int i; for (i = 0; i < 128; ++i) if (disk[i].name[0] && same(disk[i].name, name)) return i; return -1; }
static void put(const char *name, const char *text)
{
    int i = at(name);
    if (i < 0) for (i = 0; disk[i].name[0]; ++i) ;
    strcpy(disk[i].name, name);
    strcpy(disk[i].text, text);
}
static int has(const char *name, const char *text) { int i = at(name); return text ? i >= 0 && !strcmp(disk[i].text, text) : i < 0; }

static DWORD GetLastError(void) { return error; }
static void SetLastError(DWORD e) { error = e; }
static DWORD GetFileAttributes(const char *name)
{
    if (unread) { error = ERROR_ACCESS_DENIED; return 0xFFFFFFFF; }
    if (at(name) >= 0) return FILE_ATTRIBUTE_NORMAL;
    error = ERROR_FILE_NOT_FOUND;
    return 0xFFFFFFFF;
}
static int SetFileAttributes(const char *name, DWORD a) { (void)a; return at(name) >= 0; }
static const char *meanwhile;     /* another program puts its file there during the copy */
static int CopyFile(const char *from, const char *to, int keep)
{
    char text[32];
    if (meanwhile) { put("D:\\S.DLL", meanwhile); meanwhile = NULL; }
    (void)keep;
    if (at(from) < 0) return 0;
    strcpy(text, disk[at(from)].text);
    put(to, text);
    return 1;
}
static HANDLE CreateFile(const char *name, DWORD a, DWORD b, void *c, DWORD d, DWORD e, HANDLE f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return at(name) < 0 ? INVALID_HANDLE_VALUE : disk; }
static int FlushFileBuffers(HANDLE h) { (void)h; return 1; }
static int CloseHandle(HANDLE h) { (void)h; return 1; }
static int MoveFileExA(const char *from, const char *to, DWORD flags)
{
    int i = at(from);
    if (i < 0) return 0;
    if (!to) return flags == MOVEFILE_DELAY_UNTIL_REBOOT;
    if (at(to) >= 0) {
        if (!(flags & MOVEFILE_REPLACE_EXISTING) || mapped) return 0;
        disk[at(to)].name[0] = 0;
    }
    strcpy(disk[i].name, to);
    return 1;
}
static int MoveFile(const char *from, const char *to) { return MoveFileExA(from, to, 0); }
static int DeleteFile(const char *name) { if (at(name) < 0) return 0; disk[at(name)].name[0] = 0; return 1; }
static int temps(void) { int i, n = 0; for (i = 0; i < 128; ++i) n += strstr(disk[i].name, ".TMP") != NULL; return n; }
static int diskMakeTemp(void *context, const char *folder, char *out)
{
    (void)context;
    sprintf(out, "%.200s\\STR1.TMP", folder);
    if (at(out) >= 0) sprintf(out, "%.200s\\STR2.TMP", folder);
    put(out, "");
    return 1;
}
static int diskExists(void *context, const char *name) { (void)context; return at(name) >= 0; }
static int sameDiskFile(const char *a, const char *b) { return at(a) >= 0 && at(b) >= 0 && !strcmp(disk[at(a)].text, disk[at(b)].text); }
static const char *alias;     /* the file every entry's other name leads to */
static int sameFile(const char *a, const char *b)
{
    if (unread) return -1;
    if (alias && !stricmp(a, registered)) a = alias;
    return at(a) < 0 ? 0 : at(a) == at(b);
}
static int ourWave(const char *name) { return at(name) >= 0 && !strncmp(disk[at(name)].text, "ours", 4); }
static int midiProfileRead(void *context, const char *name, char *value, unsigned size)
{
    (void)context; (void)size;
    strcpy(value, registered && !strcmp(name, "midi3") ? registered : "");
    return 1;
}
static DWORD GetFullPathName(const char *name, DWORD size, char *out, char **leaf)
{
    char plain[MAX_PATH - 8], *p;
    const char *dot;
    (void)size;
    if (!*name) return 0;
    if (strlen(name) >= sizeof(plain)) return 0;
    strcpy(plain, name);
    for (p = plain; *p; ++p) if (*p == '/') *p = '\\';
    if ((dot = strstr(plain, "\\.\\")) != NULL) sprintf(out, "%.*s%s", (int)(dot - plain), plain, dot + 2);
    else strcpy(out, plain);
    if (out[strlen(out) - 1] == '.') out[strlen(out) - 1] = 0;
    *leaf = strrchr(out, '\\') ? strrchr(out, '\\') + 1 : out;
    return (DWORD)strlen(out);
}
#define printf(...) ((void)0)
#include "hostctl_wave_under_test.h"
#undef printf

#define KIT "K.DLL"
#define DLL "D:\\S.DLL"
#define SYS "C:\\SYS\\WDMWAVE.DLL"
static void fresh(const char *there)
{
    memset(disk, 0, sizeof(disk));
    mapped = unread = waveKeep = 0;
    registered = NULL;
    put(KIT, "ours new");
    if (there) put(DLL, there);
}

int main(void)
{
    int keep, map;
    for (map = 0; map < 2; ++map)
        for (keep = 0; keep < 2; ++keep) {
            fresh("ours old");
            put("D:\\S.NEW", "theirs 1");
            put("D:\\S.OLD", "theirs 2");
            put("D:\\S.N00", "ours, a text about it");
            put("D:\\S.O00", "ours, somebody's copy");
            put("D:\\STR1.TMP", "theirs 3");
            mapped = map;
            waveKeep = keep;
            check(placeWaveDll(KIT, DLL) && has(DLL, "ours new"), "an earlier one is replaced");
            check(has("D:\\S.NEW", "theirs 1") && has("D:\\S.OLD", "theirs 2"), "the names beside it stay when they are another's");
            check(has("D:\\S.N00", "ours, a text about it") && has("D:\\S.O00", "ours, somebody's copy") && has("D:\\STR1.TMP", "theirs 3"),
                  "nor does what is in them make them ours");
            check(temps() == 1 && (!map || has("D:\\S.O01", "ours old")), "the stage is gone, and the one in use has a name that was free");
        }
    for (keep = 0; keep < 2; ++keep)
        for (map = 0; map < 2; ++map) {
            fresh("theirs");
            waveKeep = keep;
            mapped = map;
            check(!placeWaveDll(KIT, DLL) && has(DLL, "theirs") && has("D:\\S.OLD", NULL), "no other program's is replaced or moved");
        }
    for (keep = 0; keep < 7; ++keep) {
        static const char *const values[] = { "wdmwave.dll", "WdmWave.dll. ", "WDMWAVE.DLL.", "C:/SYS/WDMWAVE.DLL", "C:\\SYS\\WDMWAVE.DLL.", "C:\\SYS\\.\\WDMWAVE.DLL", "C:\\Sys\\wdmwave.dll" };
        fresh(NULL);
        put(SYS, "ours old");
        waveKeep = 1;
        registered = values[keep];
        check(!placeWaveDll(KIT, SYS) && has(SYS, "ours old"), "nor one that an entry names");
    }
    fresh(NULL);
    put(SYS, "ours old");
    waveKeep = 1;
    registered = "D:\\OTHER\\WDMWAVE.DLL";
    put(registered, "ours old");
    check(placeWaveDll(KIT, SYS) && has(SYS, "ours new"), "an entry for another folder's does not matter");
    fresh(NULL);
    put(SYS, "ours old");
    waveKeep = 1;
    registered = "D:\\OTHER\\MSACM32.DRV";
    put(registered, "theirs");
    check(placeWaveDll(KIT, SYS) && has(SYS, "ours new"), "nor an entry for a file of another name");
    fresh(NULL);
    put(SYS, "ours old");
    waveKeep = 1;
    registered = "D:\\OTHER\\ALIAS.DLL";
    put("D:\\OTHER\\ALIAS.DLL", "theirs");
    alias = SYS;
    check(!placeWaveDll(KIT, SYS) && has(SYS, "ours old"), "nor one an entry names by another name");
    alias = NULL;
    for (map = 0; map < 2; ++map) {              /* every name for the old one is taken */
        char name[24];
        int i, stay = 1;
        fresh("ours old");
        put("D:\\S.OLD", "theirs");
        for (i = 0; i < 100; ++i) { sprintf(name, "D:\\S.O%02d", i); put(name, "theirs"); }
        mapped = map;
        if (map) check(!placeWaveDll(KIT, DLL) && has(DLL, "ours old") && !temps(), "one in use stays when no name is free");
        else check(placeWaveDll(KIT, DLL) && has(DLL, "ours new") && !temps(), "one that is not in use needs no other name");
        for (i = 0; i < 100; ++i) { sprintf(name, "D:\\S.O%02d", i); stay &= has(name, "theirs"); }
        check(stay && has("D:\\S.OLD", "theirs"), "and the taken names stay as they were");
    }
    fresh("theirs");
    unread = 1;
    check(!placeWaveDll(KIT, DLL) && has(DLL, "theirs"), "nor one that cannot be looked at");
    fresh(NULL);
    waveKeep = 1;
    check(placeWaveDll(KIT, DLL) && has(DLL, "ours new") && !temps(), "a free name is taken");
    fresh(NULL);
    meanwhile = "theirs";
    check(!placeWaveDll(KIT, DLL) && has(DLL, "theirs") && has("D:\\S.OLD", NULL) && !temps(), "one that came meanwhile stays");
    printf("%s: hostctl_wave_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
