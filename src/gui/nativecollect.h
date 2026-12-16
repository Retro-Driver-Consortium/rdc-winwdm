/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_NATIVE_COLLECT_H
#define WK_NATIVE_COLLECT_H

#define WK_COLLECT_PATH 260
#define WK_COLLECT_MARKER "INFO.RUN"
#define WK_COLLECT_REPORT "REPORT.TXT"
#define WK_COLLECT_PATTERN "WKI?????"
#define WK_COLLECT_SUFFIX_CAP sizeof(WK_COLLECT_PATTERN "\\W0000000.TMP")
#define WK_COLLECT_TIMEOUT 120000UL
#define WK_COLLECT_WRITE_HINT 60000UL
#define WK_COLLECT_CLOSE_WAIT 500UL

typedef enum { WK_PATH_ERROR, WK_PATH_NEW, WK_PATH_COLLISION } WkCollectPath;
typedef enum { WK_WAIT_FAILED, WK_WAIT_PENDING, WK_WAIT_EXITED } WkCollectWait;
typedef enum {
    WK_COLLECT_IDLE, WK_COLLECT_RUNNING, WK_COLLECT_OK, WK_COLLECT_CANCELLED,
    WK_COLLECT_TIMEOUT_ERROR, WK_COLLECT_MISSING, WK_COLLECT_FOLDER_ERROR,
    WK_COLLECT_LAUNCH_ERROR, WK_COLLECT_EXIT_ERROR, WK_COLLECT_READ_ERROR,
    WK_COLLECT_WAIT_ERROR
} WkCollectResult;

typedef enum { WK_COMMAND_REPORT, WK_COMMAND_INUSE, WK_COMMAND_ADOPT,
               WK_COMMAND_RELEASE } WkCollectCommand;

typedef struct {
    int (*hostExists)(const char *);
    WkCollectPath (*createFolder)(const char *);
    int (*lockFolder)(const char *);
    int (*destinationAbsent)(const char *);
    int (*launch)(const char *host, char *command, const char *output);
    WkCollectWait (*wait)(unsigned long ms);
    int (*exitCode)(unsigned long *);
    void (*terminate)(void);
    int (*readReport)(const char *);
    int (*readOutput)(const char *);
    void (*closeProcess)(void);
    void (*finishFolder)(const char *folder, int remove);
} WkCollectOps;

typedef struct {
    const WkCollectOps *ops;
    char folder[WK_COLLECT_PATH], report[WK_COLLECT_PATH];
    unsigned long started, exitCode;
    int hasExitCode;
    WkCollectResult stopping;
    WkCollectCommand command;
} WkCollector;

WkCollectResult WkCollectStart(WkCollector *, const char *host, const char *temp,
                               unsigned long ticks);
WkCollectResult WkCollectStartCommand(WkCollector *, const char *host, const char *temp,
                                      unsigned long ticks, WkCollectCommand, const char *name);
WkCollectResult WkCollectPoll(WkCollector *, unsigned long ticks);
int WkCollectWriteHint(const WkCollector *, unsigned long ticks);
void WkCollectCancel(WkCollector *);
void WkCollectClose(WkCollector *);
int WkCollectFolderName(const char *);
int WkCollectFileName(const char *);

#endif
