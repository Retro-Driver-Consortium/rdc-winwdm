/*
 * INFCONVC.EXE: RDC INF Converter's command-line form as a console
 * program (design record 0111, sections 2 and 9), for scripts and the rigs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "infconv_win.h"
#include "../../include/wkdrvset.h"
#ifdef WK_DRIVER_SETUP
#include "../../gui/drvlogic.h"
#include "../../gui/drvtext.h"
#endif

/* The core's text is CRLF already: written as it is, not through a text
 * stream, which would add a CR before each LF. */
static void print(void *arg, const char *text)
{
    DWORD done;
    WriteFile((HANDLE)arg, text, (DWORD)strlen(text), &done, NULL);
}

#ifdef WK_DRIVER_SETUP
/* /install (design record 0197): the package that was just written goes to
 * HOSTCTL of the RDC WinWDM that is installed, as Info does it. */
#define PLAN_CAP 65536UL

static int same(const char *a, const char *b)
{
    for (; *a && (*a | 32) == (*b | 32); ++a, ++b)
        ;
    return *a == *b;
}

static void say(HANDLE out, const char *text)
{
    if (out && out != INVALID_HANDLE_VALUE) {
        print(out, text);
        print(out, "\r\n");
    }
}

static int read_text(const char *path, char *text)
{
    DWORD got = 0;
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    *text = 0;
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    if (!ReadFile(file, text, PLAN_CAP - 1, &got, NULL) || got >= PLAN_CAP - 1)
        got = 0;
    CloseHandle(file);
    text[got] = 0;
    return got != 0;
}

/* HOSTCTL's run, on this console: 1 with its exit code, 0 when it did not
 * start, -1 when nothing is known of its end. The calls are looked up: only
 * this step needs them. */
static int run(const char *program, char *line, DWORD *error, DWORD *code)
{
    typedef BOOL (WINAPI *LaunchFn)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, BOOL, DWORD, LPVOID, LPCSTR,
                                    LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    typedef DWORD (WINAPI *WaitFn)(HANDLE, DWORD);
    typedef BOOL (WINAPI *CodeFn)(HANDLE, LPDWORD);
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    LaunchFn launch = (LaunchFn)GetProcAddress(kernel, "CreateProcessA");
    WaitFn wait = (WaitFn)GetProcAddress(kernel, "WaitForSingleObject");
    CodeFn exit_code = (CodeFn)GetProcAddress(kernel, "GetExitCodeProcess");
    int known;
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    *error = ERROR_PROC_NOT_FOUND;
    if (!launch || !wait || !exit_code)
        return 0;
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    if (!launch(program, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) {
        *error = GetLastError();
        return 0;
    }
    CloseHandle(process.hThread);
    known = wait(process.hProcess, INFINITE) == WAIT_OBJECT_0 && exit_code(process.hProcess, code);
    CloseHandle(process.hProcess);
    return known ? 1 : -1;
}

/* HOSTCTL's exit codes: 0 installed, 3 installed without its sound connected,
 * 2 nothing changed, 1 not finished or not known. */
static int install(const char *folder, HANDLE out)
{
    static char text[PLAN_CAP], line[2048], message[WK_DRV_TEXT];
    static WkPlan plan;
    static WkDrvResult answer;
    char path[MAX_PATH + 32], program[MAX_PATH + 32], made[MAX_PATH + 32];
    const char *why = NULL;
    DWORD error = 0, code = 2;
    unsigned i;
    int ended;
    UINT n = GetWindowsDirectoryA(program, MAX_PATH);
    if (!n || n >= MAX_PATH)
        return 2;
    if (program[n - 1] == '\\')
        program[--n] = 0;
    strcpy(made, program);
    strcpy(program + n, "\\WINWDM\\HOST\\HOSTCTL.EXE");
    if (!*folder) {
        say(out, WKT_CONVERTER_LISTING);
        return 2;
    }
    if (InfConvWinExists(program) != 1) {
        say(out, WKT_CONVERTER_NO_KIT);
        return 2;
    }
    if (strlen(folder) + 13 > sizeof(path))
        why = "files";
    else {
        strcpy(path, folder);
        strcat(path, "\\INFCONV.PLN");
        if (!read_text(path, text))
            why = "convert";
        else if (!WkPlanRead(&plan, text, WkPlanTarget(GetVersion()))) {
            say(out, WKT_CONVERTER_TARGET);
            return 2;
        } else if (!plan.count)
            why = "inf";
        else if (!WkPlanWhole(&plan)) {
            say(out, WKT_CONVERTER_SEVERAL);
            return 2;
        }
    }
    WkPlanTitles(&plan, "");
    if (!why) {
        /* A new folder of this run's own for the answer. */
        size_t end = strlen(made);
        for (i = 0; i < 1000; ++i) {
            sprintf(made + end, "\\RDCDRV.%03u", i);
            if (CreateDirectoryA(made, NULL))
                break;
            error = GetLastError();
            if (error != ERROR_ALREADY_EXISTS)
                i = 1000;
        }
        strcpy(path, made);
        strcat(path, "\\RESULT.TXT");
        why = i >= 1000 ? "write" : WkInstallCommand(line, sizeof(line), program, folder, &plan.driver[0], path);
        if (why && i < 1000)
            RemoveDirectoryA(made);
    }
    if (!why) {
        ended = run(program, line, &error, &code);
        if (!ended)
            why = "nostart";
        else if (ended > 0) {
            read_text(path, text);
            WkResultRead(&answer, text);
            WkResultCheck(&answer, code);
        }
        if (ended >= 0) {       /* it may still be running otherwise */
            DeleteFileA(path);
            RemoveDirectoryA(made);
        }
    }
    if (why) {
        code = 2;
        strcpy(answer.outcome, "refused");
        strcpy(answer.reason, why);
        if (plan.count && strlen(plan.driver[0].service) < sizeof(answer.name))
            strcpy(answer.name, plan.driver[0].service);
        sprintf(answer.error, "%lu", (unsigned long)error);
    }
    *message = 0;
    /* Another sound driver that is set up stays: Info can change that. */
    WkInstallText(message, sizeof(message), &answer, !strcmp(answer.sound, "left") ? -1 : 0);
    say(out, message);
    return *answer.outcome ? (int)code : 1;
}
#endif

int main(int argc, char **argv)
{
    InfConvWin w;
    InfConvIO io;
    int rc;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
#ifdef WK_DRIVER_SETUP
    int i, k, asked = 0, plan = 0, listing = 0, help = argc < 2;
    const int here = *WkPlanTarget(GetVersion()) != 0;
    const char **given = malloc((size_t)(argc + 2) * sizeof(*given));
    if (!given)
        return 2;
    for (i = k = 0; i < argc; ++i) {
        /* Elsewhere it is no switch of this program. */
        if (i && here && same(argv[i], "/install")) {
            asked = 1;
            continue;
        }
        plan |= i && same(argv[i], "/plan");
        listing |= i && same(argv[i], "/devices");
        help |= i && same(argv[i], "/?");
        given[k++] = argv[i];
    }
    if (asked && !plan)
        given[k++] = "/plan";
    given[k] = NULL;
    if (asked && listing && !help) {
        say(out, WKT_CONVERTER_LISTING);
        free(given);
        return 2;
    }
#endif
    InfConvWinSetup(&w, &io, out && out != INVALID_HANDLE_VALUE ? print : NULL, out);
#ifdef WK_DRIVER_SETUP
    rc = InfConvRun(k, given, &io, NULL);
    InfConvWinClose(&w);
    free(given);
    if (help && here)
        say(out, WKT_CONVERTER_HELP);
    else if (asked && rc != 2)
        rc = install(w.folder, out);
#else
    rc = InfConvRun(argc, (const char *const *)argv, &io, NULL);
    InfConvWinClose(&w);
#endif
    return rc;
}
