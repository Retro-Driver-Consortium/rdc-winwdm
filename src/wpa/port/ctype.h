/* ctype.h - the supplicant's view of the run time's classifications, in
 * place of MinGW's: its <ctype.h> takes the functions from its C library
 * (isblank and the rest as imported names); these are the project's
 * functions of rt/rtstr.c and rt/rtwpa.c by their plain names (design
 * record 0036, section 7, step 4; roadmap question 496). Found first
 * because -Iwpa/port is searched before the compiler's own headers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WPA_CTYPE_H
#define WINWDM_WPA_CTYPE_H
int isblank(int c);
int isspace(int c);
int isprint(int c);
int iscntrl(int c);
int isdigit(int c);
int islower(int c);
int isupper(int c);
int isalpha(int c);
int isalnum(int c);
int isxdigit(int c);
int isgraph(int c);
int ispunct(int c);
int toupper(int c);
int tolower(int c);
#endif
