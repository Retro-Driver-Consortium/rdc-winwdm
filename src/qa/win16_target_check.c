/* Run inside a disposable Windows 3.x guest with an existing C:\WDMQA folder.
 * /install=1.00 operates the actual wizard. After restarting Windows,
 * /check=1.00 uses the same live VxD entry points as WINWDM Info. */
#include "kit.h"
#include "wkrt.h"
#include <string.h>

static HWND waitForButton(const char *caption)
{
    DWORD start = GetTickCount();
    HWND window, button;
    MSG message;
    char text[32];
    do {
        while (PeekMessage(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessage(&message);
        }
        Yield();
        window = FindWindow(NULL, "WINWDM Setup");
        button = window ? GetDlgItem(window, 111) : NULL;
        if (button && GetWindowText(button, text, sizeof(text)) && !lstrcmp(text, caption))
            return window;
    } while (GetTickCount() - start < 30000UL);
    return NULL;
}

static int install(FILE *report)
{
    char command[] = "A:\\WIN3\\SETUP.EXE";
    char marker[PATH_CAP];
    OFSTRUCT info;
    HWND window;
    UINT length = GetWindowsDirectory(marker, sizeof(marker));
    if (!length || length > sizeof(marker) - sizeof("\\WINWDM\\KIT.ID")) return 0;
    strcat(marker, "\\WINWDM\\KIT.ID");
    if (OpenFile(marker, &info, OF_EXIST) != HFILE_ERROR) {
        fputs("An earlier installation is present.\n", report);
        return 0;
    }
    if (OpenFile(command, &info, OF_EXIST) == HFILE_ERROR) command[0] = 'B';
    if (WinExec(command, SW_SHOW) <= 31) return 0;
    window = waitForButton("&Next >");
    if (!window) return 0;
    PostMessage(window, WM_COMMAND, 111, 0);
    window = waitForButton("&Install");
    if (!window) return 0;
    if (GetDlgItem(window, 114)) return 0;
    PostMessage(window, WM_COMMAND, 111, 0);
    window = waitForButton("&Finish");
    if (!window || OpenFile(marker, &info, OF_EXIST) == HFILE_ERROR) return 0;
    PostMessage(window, WM_COMMAND, 111, 0);
    fputs("Setup installed the fixed WDM 1.00 target without a level page.\n", report);
    return 1;
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR args, int show)
{
    const char *version;
    FILE *report;
    int active, ok, installing;
    static char fileArgs[64];
    (void)app; (void)previous; (void)show;
    /* WIN.INI run= passes no arguments: take them from C:\WDMQA\ARGS.TXT. */
    if (!*args) {
        FILE *f = fopen("C:\\WDMQA\\ARGS.TXT", "r");
        if (f && fgets(fileArgs, sizeof(fileArgs), f)) {
            char *e = fileArgs + strlen(fileArgs);
            while (e > fileArgs && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
            args = fileArgs;
        }
        if (f) fclose(f);
    }
    installing = !strncmp(args, "/install=", 9);
    if (!installing && strncmp(args, "/check=", 7)) return 2;
    version = args + (installing ? 9 : 7);
    if (strcmp(version, WkTargets[WK_INDEX_100].label)) return 2;
    report = fopen(installing ? "C:\\WDMQA\\INSTALL.TXT" : "C:\\WDMQA\\LIVE.TXT", "w");
    if (!report) return 2;
    fprintf(report, "Target %s, GetWinFlags 0x%08lX\n", version, GetWinFlags());
    if (installing) {
        ok = install(report);
    } else {
        active = WkActiveTarget();
        fprintf(report, "Active target %s\n", active < 0 ? "unknown" : WkTargets[active].label);
        ok = (GetWinFlags() & WF_ENHANCED) && active == WK_INDEX_100 && WkKernelReady() && WkPciCheck();
        if (ok) fputs("Enhanced mode, filter, deferred I/O and PCI counter passed.\n", report);
    }
    fprintf(report, "%s\n", ok ? "PASS" : "FAIL");
    fclose(report);
    return ok ? 0 : 1;
}
