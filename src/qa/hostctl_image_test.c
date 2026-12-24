/* WDMHOST.SYS in System32\\Drivers when a registration is undone (hostctl.c,
 * hostPrepare and hostRemove, with hostctl_lib.h's own registration): one
 * that was there before stays. hostctl_image_test.py builds it.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned long DWORD;
typedef void *HANDLE;
typedef int BOOL;
#define FALSE 0
#define GENERIC_WRITE 0x40000000UL
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define OPEN_EXISTING 3
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define MOVEFILE_DELAY_UNTIL_REBOOT 4
#define ERROR_SUCCESS 0
#define ERROR_ACCESS_DENIED 5
#define ERROR_INVALID_DRIVE 15
#define ERROR_SHARING_VIOLATION 32
#define ERROR_FILE_EXISTS 80

#define DRIVERS "C:\\DRV"
#define IMAGE DRIVERS "\\WDMHOST.SYS"
static char image[16], stage[16];       /* the contents; "" none */
static int service, checks, failures, blind;     /* blind: the next look for a file fails */
static DWORD dataError;
static void check(int ok, const char *what) { ++checks; if (!ok) { ++failures; printf("FAIL: %s\n", what); } }

static void SetLastError(DWORD e) { (void)e; }
static DWORD GetLastError(void) { return 0; }
static HANDLE CreateFileA(const char *n, DWORD a, DWORD b, void *c, DWORD d, DWORD e, HANDLE f)
{ (void)n; (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; return image; }
static BOOL FlushFileBuffers(HANDLE h) { (void)h; return 1; }
static BOOL CloseHandle(HANDLE h) { (void)h; return 1; }
static BOOL DeleteFile(const char *path) { check(!strcmp(path, IMAGE), "only the image is deleted"); image[0] = 0; return 1; }
static BOOL MoveFileExA(const char *a, const char *b, DWORD c) { (void)a; (void)b; (void)c; return 0; }

static char *fileOf(const char *path) { return !strcmp(path, IMAGE) ? image : stage; }
static int diskExists(void *c, const char *path) { (void)c; if (blind) { blind = 0; return 0; } return !strncmp(path, "K:", 2) || fileOf(path)[0]; }
static int dataMakeTemp(void *c, const char *folder, char *out) { (void)c; sprintf(out, "%.20s\\T.TMP", folder); return 1; }
static int dataCopyWhole(void *c, const char *from, const char *to) { (void)c; (void)from; strcpy(fileOf(to), "kit"); return 1; }
static int dataMoveNew(void *c, const char *from, const char *to)
{ (void)c; if (fileOf(to)[0]) return 0; strcpy(fileOf(to), fileOf(from)); fileOf(from)[0] = 0; return 1; }
static int diskWritable(void *c, const char *path) { (void)c; (void)path; return 1; }
static int diskRemove(void *c, const char *path) { (void)c; fileOf(path)[0] = 0; return 1; }
static int sameDiskFile(const char *from, const char *to) { (void)from; return !strcmp(fileOf(to), "kit"); }
static int replaceDriver(const char *drivers, const char *from, const char *to) { (void)drivers; (void)from; strcpy(fileOf(to), "kit"); return 1; }

#include "hostctl_image_under_test.h"

static int openT(void *c, void **out) { (void)c; *out = image; return 1; }
static int createT(void *c, void *scm) { (void)c; (void)scm; if (service) return 0; service = 1; return 1; }
static int doneT(void *c, void *scm) { (void)c; (void)scm; return 1; }
static int deleteT(void *c, void *scm) { (void)c; (void)scm; service = 0; return 1; }
static void closeT(void *c, void *h) { (void)c; (void)h; }
static int presentT(void *c, void *scm) { (void)c; (void)scm; return service; }
static int heldT(void *c) { (void)c; return 0; }
static int soundT(void *c) { (void)c; return 1; }
static const HcHost ops = {NULL, hostRemove, openT, createT, doneT, deleteT, closeT, presentT, hostPrepare, heldT, soundT};

int main(void)
{
    int install, there, before, look;
    for (look = 0; look < 2; ++look)
      for (install = 0; install < 2; ++install)
        for (there = 0; there < 2; ++there)
            for (before = 0; before < 2; ++before) {    /* the service is one of an earlier run that was cut */
                strcpy(image, there || before ? "kit" : "");
                service = before;
                hostImageOurs = 0;
                blind = look;
                check((install ? HcHostInstall : HcHostRegister)(&ops, DRIVERS, "K:\\HOST") == (before ? HC_HOST_PRESENT : HC_HOST_CREATED) &&
                      !strcmp(image, "kit") && !stage[0], "registered");
                blind = 0;
                check(HcHostUnregister(&ops, DRIVERS) == HC_HOST_REMOVED && !service, "undone");
                if (there || before) check(!strcmp(image, "kit"), "an image that was there before stays");
                else if (install) check(!strcmp(image, "kit"), "one that a replacing move put there stays");
                else check(!image[0], "the image that this run placed goes");
            }
    strcpy(image, "theirs");
    hostImageOurs = 0;
    check(HcHostRegister(&ops, DRIVERS, "K:\\HOST") == HC_HOST_FAILED && !strcmp(image, "theirs") && !service, "another image refuses");
    printf("%s: hostctl_image_test: %d checks, %d failed\n", failures ? "FAIL" : "PASS", checks, failures);
    return failures != 0;
}
