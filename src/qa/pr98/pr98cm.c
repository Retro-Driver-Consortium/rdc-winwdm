/* PR98CM: the guest-side step tool of record 0113's readings R2 and R6 on Windows 98 SE and Me. A test program,
   never part of a release. Arguments run in order:
     /sleep N        wait N seconds
     /walk [text]    print every devnode id holding text (case-insensitive; no text prints all) with its status
                     flags and problem code
     /disable text   CM_Disable_DevNode on the first devnode whose id holds text (the parent's stop)
     /enable text    CM_Enable_DevNode on the same kind of match (the parent's start)
     /standby        SetSystemPowerState(suspend, force) and report when it returns (after the wake)
   Each step prints one line starting "PR98CM". Copyright (c) 2026 Retro Driver Consortium.
   SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

typedef DWORD (WINAPI *PF_LOCATE)(DWORD *, char *, ULONG);
typedef DWORD (WINAPI *PF_REL)(DWORD *, DWORD, ULONG);
typedef DWORD (WINAPI *PF_ID)(DWORD, char *, ULONG, ULONG);
typedef DWORD (WINAPI *PF_STATUS)(ULONG *, ULONG *, DWORD, ULONG);
typedef DWORD (WINAPI *PF_DEV)(DWORD, ULONG);
typedef BOOL (WINAPI *PF_POWER)(BOOL, BOOL);

static PF_REL pChild, pSibling;
static PF_ID pId;
static PF_STATUS pStatus;
static HMODULE cm;
static DWORD rootNode;

static int has(const char *s, const char *sub)
{
    char a[512], b[256];
    int i;
    for (i = 0; s[i] && i < 511; ++i) a[i] = (char)((s[i] >= 'a' && s[i] <= 'z') ? s[i] - 32 : s[i]);
    a[i] = 0;
    for (i = 0; sub[i] && i < 255; ++i) b[i] = (char)((sub[i] >= 'a' && sub[i] <= 'z') ? sub[i] - 32 : sub[i]);
    b[i] = 0;
    return strstr(a, b) != NULL;
}

/* with act 0 print the matches; with act 1 stop at the first match and return its node */
static DWORD walk(DWORD node, int depth, const char *filter, int act, int *shown)
{
    DWORD child, sib, cr, found;
    char id[512];
    ULONG flags, problem;
    for (;;) {
        id[0] = 0;
        pId(node, id, sizeof(id), 0);
        if (!filter || has(id, filter)) {
            if (act) return node;
            flags = problem = 0;
            cr = pStatus(&flags, &problem, node, 0);
            printf("PR98CM devnode %s result %lu status %08lx problem %lu\n", id, (unsigned long)cr,
                   (unsigned long)flags, (unsigned long)problem);
            ++*shown;
        }
        if (depth < 16 && pChild(&child, node, 0) == 0) {
            found = walk(child, depth + 1, filter, act, shown);
            if (found) return found;
        }
        if (pSibling(&sib, node, 0) != 0) break;
        node = sib;
    }
    return 0;
}

static void devstep(const char *what, const char *proc, const char *filter)
{
    PF_DEV f = (PF_DEV)GetProcAddress(cm, proc);
    int shown = 0;
    DWORD node, cr;
    char id[512];
    if (!f) { printf("PR98CM %s FAIL no %s in CFGMGR32\n", what, proc); return; }
    node = walk(rootNode, 0, filter, 1, &shown);
    if (!node) { printf("PR98CM %s FAIL no devnode holds '%s'\n", what, filter); return; }
    id[0] = 0;
    pId(node, id, sizeof(id), 0);
    cr = f(node, 0);
    printf("PR98CM %s %s result %lu\n", what, id, (unsigned long)cr);
}

int main(int argc, char **argv)
{
    int i, shown;
    DWORD cr;
    PF_LOCATE locate;
    cm = LoadLibraryA("CFGMGR32.DLL");
    if (!cm) { printf("PR98CM FAIL no CFGMGR32.DLL\n"); return 2; }
    locate = (PF_LOCATE)GetProcAddress(cm, "CM_Locate_DevNodeA");
    pChild = (PF_REL)GetProcAddress(cm, "CM_Get_Child");
    pSibling = (PF_REL)GetProcAddress(cm, "CM_Get_Sibling");
    pId = (PF_ID)GetProcAddress(cm, "CM_Get_Device_IDA");
    pStatus = (PF_STATUS)GetProcAddress(cm, "CM_Get_DevNode_Status");
    if (!locate || !pChild || !pSibling || !pId || !pStatus) { printf("PR98CM FAIL missing CFGMGR32 entry\n"); return 2; }
    cr = locate(&rootNode, NULL, 0);
    if (cr != 0) { printf("PR98CM FAIL CM_Locate_DevNode root %lu\n", (unsigned long)cr); return 2; }
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "/sleep") && i + 1 < argc) {
            printf("PR98CM sleep %s\n", argv[i + 1]);
            fflush(stdout);
            Sleep((DWORD)atoi(argv[++i]) * 1000UL);
        } else if (!strcmp(argv[i], "/walk")) {
            const char *f = (i + 1 < argc && argv[i + 1][0] != '/') ? argv[++i] : NULL;
            shown = 0;
            walk(rootNode, 0, f, 0, &shown);
            printf("PR98CM walk %s: %d shown\n", f ? f : "(all)", shown);
        } else if (!strcmp(argv[i], "/disable") && i + 1 < argc) {
            devstep("disable", "CM_Disable_DevNode", argv[++i]);
        } else if (!strcmp(argv[i], "/enable") && i + 1 < argc) {
            devstep("enable", "CM_Enable_DevNode", argv[++i]);
        } else if (!strcmp(argv[i], "/standby")) {
            PF_POWER p = (PF_POWER)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetSystemPowerState");
            if (!p) {
                printf("PR98CM standby FAIL no SetSystemPowerState\n");
            } else {
                BOOL ok;
                printf("PR98CM standby begin\n");
                fflush(stdout);
                ok = p(TRUE, TRUE);
                printf("PR98CM standby returned %d error %lu\n", (int)ok, (unsigned long)GetLastError());
            }
        } else {
            printf("PR98CM FAIL unknown argument %s\n", argv[i]);
            return 2;
        }
        fflush(stdout);
    }
    return 0;
}
