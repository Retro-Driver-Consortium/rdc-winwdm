/* rtargs.c - the argument vector of WINWDM's Win32 console programs, split
 * from the command line as Microsoft's C run time documents it ("Parsing C
 * command-line arguments") (design record 0023, section 4.2). Written for
 * this project.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkrt.h"

#define PUT(ch) do { if (text) *text++ = (ch); } while (0)

/* The program's name, argv[0], runs to the first blank, or within double
 * quotes to the closing one, with no other rule. Each later argument is
 * delimited by blanks; double quotes group, and within a quoted part two
 * double quotes give one; 2n backslashes before a double quote give n and
 * the quote opens or closes a part, 2n+1 give n and a literal quote; other
 * backslashes are literal. Returns the count; fills argv (ended by NULL)
 * and text when given. text needs strlen(c) plus the count plus 1 bytes. */
int WkSplitArgs(const char *c, char **argv, char *text)
{
    int argc = 0, quoted, slashes;
    while (*c == ' ' || *c == '\t') ++c;
    if (*c) {
        if (argv) argv[argc] = text;
        ++argc;
        if (*c == '"') {
            for (++c; *c && *c != '"'; ++c) PUT(*c);
            if (*c) ++c;
        } else {
            for (; *c && *c != ' ' && *c != '\t'; ++c) PUT(*c);
        }
        PUT(0);
    }
    for (;;) {
        while (*c == ' ' || *c == '\t') ++c;
        if (!*c) break;
        if (argv) argv[argc] = text;
        ++argc; quoted = 0;
        while (*c && (quoted || (*c != ' ' && *c != '\t'))) {
            if (*c == '\\') {
                for (slashes = 0; *c == '\\'; ++c) ++slashes;
                if (*c == '"') {
                    for (; slashes >= 2; slashes -= 2) PUT('\\');
                    if (slashes) { PUT('"'); ++c; }
                } else {
                    for (; slashes; --slashes) PUT('\\');
                }
            } else if (*c == '"') {
                if (quoted && c[1] == '"') { PUT('"'); c += 2; }
                else { quoted = !quoted; ++c; }
            } else {
                PUT(*c); ++c;
            }
        }
        PUT(0);
    }
    if (argv) argv[argc] = NULL;
    return argc;
}
