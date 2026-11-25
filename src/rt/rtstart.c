/* rtstart.c - the start-ups of WINWDM's Win32 programs (design record
 * 0023). Written for this project. Each is compiled into an object of its
 * own (-dWK_GUI, -dWK_CONSOLE, -dWK_DLL) and named to the linker with
 * "option start".
 *
 * The compiler's objects ask for a start-up by name: one holding WinMain
 * refers to _wstart_, one holding main to _cstart_ and __argc, and a DLL's
 * object to __DLLstart_. Those names are
 * defined here, so that nothing of the compiler's library is searched for
 * them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"

#if defined(WK_GUI)
int PASCAL WinMain(HINSTANCE, HINSTANCE, LPSTR, int);

/* The command line after the program's name and the blanks after it. */
static char *arguments(char *c)
{
    if (*c == '"') { for (++c; *c && *c != '"'; ++c) ; if (*c) ++c; }
    else while (*c && *c != ' ' && *c != '\t') ++c;
    while (*c == ' ' || *c == '\t') ++c;
    return c;
}

/* The entry point of a windowed program. The show command is SW_SHOWNORMAL:
 * Windows takes the one its launcher gave in the process's start-up
 * information in place of it at the program's first ShowWindow, so no
 * GetStartupInfoA (an import the programs did not have) is needed. */
void _wstart(void)
{
    ExitProcess((UINT)WinMain(GetModuleHandleA(NULL), NULL, arguments(GetCommandLineA()), SW_SHOWNORMAL));
}

#elif defined(WK_CONSOLE)
int main(int argc, char **argv);

/* The argument count, a name an object holding main asks the linker for. */
int _argc;

/* The entry point of a console program, by the name an object holding main
 * asks the linker for. */
void _cstart(void)
{
    const char *line = GetCommandLineA();
    int argc = WkSplitArgs(line, NULL, NULL);
    char **argv = malloc((argc + 1) * sizeof(char *) + strlen(line) + argc + 1);
    if (!argv) ExitProcess(255);
    WkSplitArgs(line, argv, (char *)(argv + argc + 1));
    _argc = argc;
    ExitProcess((UINT)main(argc, argv));
}

#elif defined(WK_DLL)
BOOL APIENTRY LibMain(HANDLE module, DWORD reason, LPVOID reserved);

/* The entry point of a DLL: its own LibMain, as the compiler's start-up
 * called it. */
BOOL WINAPI WkStartDll(HANDLE module, DWORD reason, LPVOID reserved)
{
    return LibMain(module, reason, reserved);
}

/* Not called: the name a DLL's object asks the linker for. */
void __DLLstart(void)
{
}
#endif
