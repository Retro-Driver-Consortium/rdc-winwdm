/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "nativecollect.h"
#include "nativeadopt.h"
#include <string.h>

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c + 'A' - 'a') : c;
}

static int matches(const char *name, const char *pattern)
{
    while (*name && *pattern) {
        char c = upper(*name++);
        if (*pattern == '?') {
            if (!(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'F')) return 0;
        } else if (c != *pattern) return 0;
        ++pattern;
    }
    return !*pattern && !*name;
}

int WkCollectFolderName(const char *name)
{
    return matches(name, WK_COLLECT_PATTERN);
}

int WkCollectFileName(const char *name)
{
    return matches(name, WK_COLLECT_MARKER) || matches(name, WK_COLLECT_REPORT) ||
           matches(name, "W???????.TMP");
}

WkCollectResult WkCollectStart(WkCollector *run, const char *host, const char *temp,
                               unsigned long ticks)
{
    return WkCollectStartCommand(run, host, temp, ticks, WK_COMMAND_REPORT, "");
}

WkCollectResult WkCollectStartCommand(WkCollector *run, const char *host, const char *temp,
                                      unsigned long ticks, WkCollectCommand action, const char *name)
{
    static const char hex[] = "0123456789ABCDEF";
    char command[2 * WK_COLLECT_PATH + WK_ADOPT_NAME_MAX + 32];
    unsigned attempt, i;
    size_t prefix = strlen(temp);
    run->command = action;
    run->hasExitCode = 0;
    if ((action == WK_COMMAND_ADOPT || action == WK_COMMAND_RELEASE) && !WkAdoptName(name))
        return WK_COLLECT_LAUNCH_ERROR;
    run->stopping = WK_COLLECT_IDLE;
    if (!*host || strlen(host) >= WK_COLLECT_PATH || !run->ops->hostExists(host)) return WK_COLLECT_MISSING;
    if (!prefix || prefix + WK_COLLECT_SUFFIX_CAP > WK_COLLECT_PATH ||
        temp[prefix - 1] != '\\' || strchr(host, '"') || strchr(temp, '"'))
        return WK_COLLECT_FOLDER_ERROR;
    memcpy(run->folder, temp, prefix);
    for (attempt = 0; attempt < 64; ++attempt) {
        unsigned long name = ticks + attempt;
        WkCollectPath result;
        memcpy(run->folder + prefix, "WKI00000", sizeof("WKI00000"));
        for (i = 0; i < 5; ++i) {
            run->folder[prefix + 7 - i] = hex[name & 15];
            name >>= 4;
        }
        result = run->ops->createFolder(run->folder);
        if (result == WK_PATH_NEW) break;
        if (result != WK_PATH_COLLISION) return WK_COLLECT_FOLDER_ERROR;
    }
    if (attempt == 64) return WK_COLLECT_FOLDER_ERROR;
    if (!run->ops->lockFolder(run->folder)) {
        /* The marker did not establish ownership of the contents. */
        return WK_COLLECT_FOLDER_ERROR;
    }
    strcpy(run->report, run->folder);
    strcat(run->report, "\\" WK_COLLECT_REPORT);
    if (!run->ops->destinationAbsent(run->report)) {
        run->ops->finishFolder(run->folder, 0);
        return WK_COLLECT_FOLDER_ERROR;
    }
    strcpy(command, "\"");
    strcat(command, host);
    switch (action) {
    case WK_COMMAND_REPORT:
        strcat(command, "\" log collect \"");
        strcat(command, run->report);
        strcat(command, "\"");
        break;
    case WK_COMMAND_INUSE:
        strcat(command, "\" wdm120 inuse");
        break;
    case WK_COMMAND_ADOPT:
    case WK_COMMAND_RELEASE:
        strcat(command, action == WK_COMMAND_ADOPT ? "\" wdm120 adopt \"" : "\" wdm120 release \"");
        strcat(command, name);
        strcat(command, "\"");
        break;
    }
    if (!run->ops->launch(host, command, action == WK_COMMAND_REPORT ? NULL : run->report)) {
        run->ops->finishFolder(run->folder, 1);
        return WK_COLLECT_LAUNCH_ERROR;
    }
    run->started = ticks;
    return WK_COLLECT_RUNNING;
}

static void finish(WkCollector *run, int remove)
{
    run->ops->closeProcess();
    run->ops->finishFolder(run->folder, remove);
}

static int writesDriver(const WkCollector *run)
{
    return run->command == WK_COMMAND_ADOPT || run->command == WK_COMMAND_RELEASE;
}

static unsigned long elapsedTicks(const WkCollector *run, unsigned long ticks)
{
    /* GetTickCount wraps at 32 bits even on a 64-bit test host. */
    return (ticks - run->started) & 0xffffffffUL;
}

int WkCollectWriteHint(const WkCollector *run, unsigned long ticks)
{
    return writesDriver(run) && elapsedTicks(run, ticks) >= WK_COLLECT_WRITE_HINT;
}

static void stop(WkCollector *run, WkCollectResult reason)
{
    if (run->stopping == WK_COLLECT_IDLE) {
        run->stopping = reason;
        run->ops->terminate();
    }
}

WkCollectResult WkCollectPoll(WkCollector *run, unsigned long ticks)
{
    WkCollectResult result = run->stopping;
    WkCollectWait state = run->ops->wait(0);
    if (state == WK_WAIT_PENDING) {
        if (!writesDriver(run) && elapsedTicks(run, ticks) >= WK_COLLECT_TIMEOUT)
            stop(run, WK_COLLECT_TIMEOUT_ERROR);
        return WK_COLLECT_RUNNING;
    }
    if (state == WK_WAIT_FAILED) {
        if (!writesDriver(run)) run->ops->terminate();
        finish(run, 0);
        return result == WK_COLLECT_IDLE ? WK_COLLECT_WAIT_ERROR : result;
    }
    if (result == WK_COLLECT_IDLE) {
        run->hasExitCode = run->ops->exitCode(&run->exitCode);
        if (run->command != WK_COMMAND_REPORT) {
            int read = run->ops->readOutput(run->report);
            if (!run->hasExitCode) result = WK_COLLECT_EXIT_ERROR;
            else result = read ? WK_COLLECT_OK : WK_COLLECT_READ_ERROR;
        } else if (!run->hasExitCode || run->exitCode) result = WK_COLLECT_EXIT_ERROR;
        else result = run->ops->readReport(run->report) ? WK_COLLECT_OK : WK_COLLECT_READ_ERROR;
    }
    finish(run, 1);
    return result;
}

void WkCollectCancel(WkCollector *run)
{
    if (!writesDriver(run)) stop(run, WK_COLLECT_CANCELLED);
}

void WkCollectClose(WkCollector *run)
{
    /* Leave an adoption transaction running so HOSTCTL can finish or roll back. */
    if (writesDriver(run)) {
        finish(run, run->ops->wait(0) == WK_WAIT_EXITED);
        return;
    }
    run->ops->terminate();
    finish(run, run->ops->wait(WK_COLLECT_CLOSE_WAIT) == WK_WAIT_EXITED);
}
