/* The drivers that use the kit on NT 3.1 to 4.0 and Windows 95, for Info
 * (design record 0170, section 13). Reads only, through the caller's
 * operations, so that the host test runs it over a made registry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_HOSTED_H
#define WK_HOSTED_H

#define WK_HOSTED_ROWS 200              /* drivers shown; more are counted */
#define WK_HOSTED_PATH 260
#define WK_HOSTED_TEXT (60U * 1024)     /* the edit control's limit on 95 and NT 3.1 */

/* The roots a key is opened under when its parent is NULL. */
enum { WK_HOSTED_MACHINE, WK_HOSTED_DYNAMIC };
/* Each read answers one of these. */
enum { WK_HOSTED_ERROR = -1, WK_HOSTED_NONE = 0, WK_HOSTED_FOUND = 1 };

typedef struct {
    void *context;
    int (*open)(void *context, int root, void *parent, const char *name, void **key);
    int (*subkey)(void *context, void *key, unsigned long index, char *name, unsigned long capacity);
    /* bytes: the capacity, then the size read. A value that does not fit is
     * WK_HOSTED_ERROR. */
    int (*value)(void *context, void *key, const char *name, unsigned long *type,
                 void *data, unsigned long *bytes);
    void (*close)(void *context, void *key);
    int (*file)(void *context, const char *path);
    /* [WINWDM] of SYSTEM.INI; 0 when the entry is not there. */
    int (*setting)(void *context, const char *name, char *text, unsigned capacity);
    char windows[WK_HOSTED_PATH];
    int nt;
    int running;                        /* NT: the host answered its level request */
    const char *levels;                 /* its answer, "" when it did not */
} WkHostedOps;

typedef struct {
    char name[128];                     /* the service, or the device's description */
    char device[200];                   /* 95: the path under Enum */
    char image[WK_HOSTED_PATH];
    char driver[64];                    /* 95: the software key */
    unsigned long status, devices, problem;
    unsigned level;                     /* 0: not known */
    unsigned char imageRead, imageFile; /* 0 none, 1 there, 2 missing, 3 not known */
    unsigned char hasStatus, hasDevices, disabled, present;
} WkHostedRow;

typedef struct {
    const WkHostedOps *ops;
    WkHostedRow rows[WK_HOSTED_ROWS];
    unsigned long index[3], total;
    void *keys[3];
    char names[3][200];                 /* a device ID is at most 200 characters */
    unsigned phase, count, reported, system, unreadable, streak;
    unsigned char installed, ignore;
} WkHosted;

void WkHostedBegin(WkHosted *list, const WkHostedOps *ops);
/* Reads at most one key. 1 while there is more to read. */
int WkHostedStep(WkHosted *list);
void WkHostedEnd(WkHosted *list);
/* One driver's lines, as in the whole text. */
void WkHostedRenderOne(const WkHosted *list, unsigned index, char *out, unsigned capacity);
void WkHostedRender(const WkHosted *list, char *out, unsigned capacity);

#endif
