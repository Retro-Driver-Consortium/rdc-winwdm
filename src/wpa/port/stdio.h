/* stdio.h - the supplicant's view of the run time's stream interface, in
 * place of MinGW's: its <stdio.h> maps the formatted output to its own
 * wrappers, which would pull in its C library; this header declares the
 * project's functions of rt/ by their plain names instead (design record
 * 0036, section 7, step 4; roadmap question 496). Found first because
 * -Iwpa/port is searched before the compiler's own headers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WPA_STDIO_H
#define WINWDM_WPA_STDIO_H
#include "wkrt.h"
FILE *fdopen(int fd, const char *mode);
int fputc(int c, FILE *f);
int putchar(int c);
#endif
