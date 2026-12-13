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

/* The core's text is CRLF already: written as it is, not through a text
 * stream, which would add a CR before each LF. */
static void print(void *arg, const char *text)
{
    DWORD done;
    WriteFile((HANDLE)arg, text, (DWORD)strlen(text), &done, NULL);
}

int main(int argc, char **argv)
{
    InfConvWin w;
    InfConvIO io;
    int rc;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    InfConvWinSetup(&w, &io, out && out != INVALID_HANDLE_VALUE ? print : NULL, out);
    rc = InfConvRun(argc, (const char *const *)argv, &io, NULL);
    InfConvWinClose(&w);
    return rc;
}
