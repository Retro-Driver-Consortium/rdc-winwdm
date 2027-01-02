/* SETUP.EXE /REDIST: another program runs RDC WinWDM's Setup (design record
 * 0220). What was read of the computer goes in, what is to be done and the
 * answer come out; setup_launcher.c does the reading and the running.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_REDIST_H
#define WK_SETUP_REDIST_H

#include <string.h>

/* The exit codes. 9 comes from /STATUS alone. */
enum {
    WK_RD_READY, WK_RD_RESTART, WK_RD_NOTHING, WK_RD_NOT_AVAILABLE, WK_RD_BLOCKED,
    WK_RD_BUSY, WK_RD_FAILED, WK_RD_BAD_CALL, WK_RD_NOT_ADMIN, WK_RD_NEEDED
};
static const char *const wkRdNames[] = {
    "READY", "RESTART", "NOTHING_TO_INSTALL", "NOT_AVAILABLE", "BLOCKED",
    "BUSY", "FAILED", "BAD_CALL", "NOT_ADMIN", "NEEDED"
};

/* What the Setups end with when the starter has set WK_RD_VARIABLE. */
#define WK_RD_VARIABLE "RDCWINWDM_REDIST"
enum { WK_RD_CHILD_DONE = 0, WK_RD_CHILD_BLOCKED = 4, WK_RD_CHILD_BUSY = 5, WK_RD_CHILD_RESTART = 10 };

enum {
    WK_RD_95, WK_RD_98, WK_RD_98SE, WK_RD_ME, WK_RD_NT3, WK_RD_NT4,
    WK_RD_2000, WK_RD_XP, WK_RD_2003, WK_RD_LATER, WK_RD_SYSTEMS
};
/* native: the level Windows itself reports, 0 for none; offered: the levels
 * its Setup can give (installer/levels.json); base: the kit's level where
 * nothing is recorded; own600: the kit's framework needs WDM 6.00 there. */
static const struct {
    const char *name;
    unsigned native, base, offered[5];
    int own600;
} wkRdSystems[WK_RD_SYSTEMS] = {
    { "95", 0, 0x100, { 0x100, 0x105, 0x110, 0x120, 0x600 }, 0 },
    { "98", 0x100, 0x100, { 0x120, 0x600 }, 1 },
    { "98SE", 0x100, 0x100, { 0x120, 0x600 }, 1 },
    { "ME", 0x105, 0x105, { 0x120, 0x600 }, 1 },
    { "NT3", 0, 0x110, { 0x100, 0x105, 0x110, 0x120, 0x600 }, 0 },
    { "NT4", 0, 0x110, { 0x100, 0x105, 0x110, 0x120, 0x600 }, 0 },
    { "2000", 0x110, 0x110, { 0x120, 0x600 }, 1 },
    { "XP", 0x120, 0x120, { 0x600 }, 1 },
    { "2003", 0x130, 0x130, { 0x600 }, 1 },
    { "LATER", 0x600, 0x600, { 0 }, 0 }
};

/* GetVersion's answer, and for Windows 98 the build. -1: none of them. */
static int WkRdSystem(unsigned long version, unsigned build98)
{
    unsigned major = version & 0xff, minor = (version >> 8) & 0xff;
    if (version & 0x80000000UL) {
        if (major != 4) return -1;              /* Win32s too */
        return minor == 0 ? WK_RD_95 : minor == 10 ? (build98 >= 2222 ? WK_RD_98SE : WK_RD_98) :
               minor == 90 ? WK_RD_ME : -1;
    }
    if (major == 3) return minor == 10 || minor == 50 || minor == 51 ? WK_RD_NT3 : -1;
    if (major == 4) return WK_RD_NT4;
    if (major == 5) return minor == 0 ? WK_RD_2000 : minor == 1 ? WK_RD_XP : WK_RD_2003;
    return major > 5 ? WK_RD_LATER : -1;
}

static int WkRdSame(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        char c = a[i], d = b[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (d >= 'a' && d <= 'z') d -= 'a' - 'A';
        if (c != d) return 0;
        if (!c) return 1;
    }
    return 1;
}

/* A version as one number, a byte for each part, so that 1.10 is higher than
 * 1.9. A kit had two parts up to 1.10 and has four from 1.11.0.0 on; 0 for
 * anything else. LIMIT characters are the text, or it ends before. */
#define WK_RD_KIT_NUMBER(a, b, c, d) ((unsigned)(a) << 24 | (b) << 16 | (c) << 8 | (d))

static unsigned WkRdVersion(const char *text, size_t limit)
{
    unsigned value = 0, part;
    size_t i = 0, digits;
    int k;
    for (k = 0; k < 4; ++k) {
        for (part = 0, digits = 0; i < limit && text[i] >= '0' && text[i] <= '9' && digits < 3; ++i, ++digits)
            part = part * 10 + (unsigned)(text[i] - '0');
        if (!digits || part > 255) return 0;
        value = value << 8 | part;
        if (i >= limit || !text[i]) {
            if (k == 1) value <<= 16;
            return k == 3 || (k == 1 && value < WK_RD_KIT_NUMBER(1, 11, 0, 0)) ? value : 0;
        }
        if (text[i++] != '.') return 0;
    }
    return 0;
}

/* The levels of /WDM=, and as the kit writes them: 0 for none of them. */
static unsigned WkRdLevel(const char *text, size_t n)
{
    static const struct { const char *text; unsigned level; } levels[] = {
        { "1.00", 0x100 }, { "1.0", 0x100 }, { "1.05", 0x105 }, { "1.10", 0x110 }, { "1.20", 0x120 },
        { "6.00", 0x600 }, { "6.0", 0x600 }
    };
    unsigned i;
    for (i = 0; i < sizeof(levels) / sizeof(*levels); ++i)
        if (strlen(levels[i].text) == n && !memcmp(levels[i].text, text, n)) return levels[i].level;
    return 0;
}

typedef struct {
    unsigned wdm;               /* at least; 0x100 without /WDM= */
    int status, kmdf, sound;
    char report[260];           /* empty: none */
} WK_RD_REQUEST;

/* TAIL is the command line behind the program's name. 0: /REDIST is not in
 * it, and the call is none of this; 1: read; -1: /REDIST is not its first
 * word, a wrong word, a repeated one, or a value that is none. */
static int WkRdParse(const char *tail, WK_RD_REQUEST *request)
{
    int words = 0, level = 0, first = 0;
    memset(request, 0, sizeof(*request));
    request->wdm = 0x100;
    for (;;) {
        char word[sizeof(request->report) + 16];
        size_t n = 0;
        int quoted = 0, wrong = 0;
        while (*tail == ' ' || *tail == '\t') ++tail;
        if (!*tail) break;
        for (; *tail && (quoted || (*tail != ' ' && *tail != '\t')); ++tail) {
            if (*tail == '"') quoted = !quoted;
            else if (n < sizeof(word) - 1) word[n++] = *tail;
            else wrong = 1;
        }
        word[n] = 0;
        if (!words++) {
            first = !wrong && WkRdSame(word, "/REDIST", 8);
            if (first && quoted) return -1;
            continue;
        }
        if (!first) {
            /* Anywhere else it is a mistake, not a call of the usual Setup. */
            if (!wrong && WkRdSame(word, "/REDIST", 8)) return -1;
            continue;
        }
        if (quoted || wrong) return -1;
        if (WkRdSame(word, "/STATUS", 8) && !request->status) request->status = 1;
        else if (WkRdSame(word, "/KMDF", 6) && !request->kmdf) request->kmdf = 1;
        else if (WkRdSame(word, "/SOUND", 7) && !request->sound) request->sound = 1;
        else if (WkRdSame(word, "/WDM=", 5) && !level) {
            level = 1;
            request->wdm = WkRdLevel(word + 5, n - 5);
            if (!request->wdm) return -1;
        } else if (WkRdSame(word, "/REPORT=", 8) && !request->report[0] && n > 8 && n - 8 < sizeof(request->report))
            memcpy(request->report, word + 8, n - 7);
        else return -1;
    }
    return first;
}

/* The framework that KMDF drivers get. OTHER: Microsoft's, not put there by Setup. */
enum { WK_RD_KMDF_NONE, WK_RD_KMDF_RDC, WK_RD_KMDF_MS19, WK_RD_KMDF_MS111, WK_RD_KMDF_OTHER };
static const char *const wkRdKmdf[] = { "none", "rdc", "microsoft 1.9", "microsoft 1.11", "microsoft" };

typedef struct {
    int system;                 /* wkRdSystems */
    unsigned installed;         /* WkRdVersion; 0: no kit, or none whose version can be told */
    int unknown;                /* a record that cannot be read or names no version */
    int unfinished;             /* a run of Setup was cut */
    int wizard;                 /* the Program Manager wizard's kit */
    unsigned level;             /* what a driver is told; 0: nothing is recorded */
    unsigned limit;             /* no more than this whatever Setup writes: a setting made by hand; 0: none */
    int kmdf, sound;
    int restart;                /* one is outstanding */
    int disabled;               /* NT 3.1 to 4.0: the driver host's service is */
    int legacy;                 /* 95, 98, Me: Microsoft's KMDF files of an earlier kit wait for Setup */
} WK_RD_STATE;

static const char wkRdLegacy[] =
    "Microsoft's KMDF files of an earlier RDC WinWDM are in the way. Run the Setup of RDC WinWDM by hand.";

/* The oldest kit that Setup upgrades. */
#define WK_RD_OLDEST WK_RD_KIT_NUMBER(1, 5, 0, 0)

/* The level asked for, as this Windows can have it: the lowest one on offer
 * that is not below it, Windows' own included; 0: none. */
static unsigned WkRdWanted(const WK_RD_REQUEST *request, const WK_RD_STATE *state)
{
    const unsigned *offered = wkRdSystems[state->system].offered;
    unsigned wdm = request->wdm, i;
    /* Microsoft's framework needs it in the driver host. */
    if (request->kmdf && (state->kmdf == WK_RD_KMDF_MS111 ? !wkRdSystems[state->system].native :
                                                            wkRdSystems[state->system].own600)) wdm = 0x600;
    if (wdm <= wkRdSystems[state->system].native) return wkRdSystems[state->system].native;
    for (i = 0; i < 5 && offered[i]; ++i)
        if (offered[i] >= wdm) return offered[i];
    return 0;
}

static int WkRdNative(const WK_RD_REQUEST *request, const WK_RD_STATE *state)
{
    return state->system == WK_RD_LATER ||
           (!request->kmdf && request->wdm <= wkRdSystems[state->system].native);
}

/* What was asked for, but for the version, is there. */
static int WkRdHeld(const WK_RD_REQUEST *request, const WK_RD_STATE *state)
{
    unsigned level = state->level ? state->level : wkRdSystems[state->system].base;
    return state->installed && !state->unknown && !state->unfinished && !state->disabled &&
           WkRdWanted(request, state) && level >= WkRdWanted(request, state) &&
           (!request->kmdf || state->kmdf == WK_RD_KMDF_RDC || state->kmdf == WK_RD_KMDF_MS111) &&
           (!request->sound || state->system != WK_RD_95 || state->sound);
}

#define WK_RD_COMMAND 64

/* The answer, or -1: Setup has to run, with the switches of COMMAND
 * (WK_RD_COMMAND characters). OWN is this Setup's version; WHY takes a line for the report. */
static int WkRdDecide(const WK_RD_REQUEST *request, const WK_RD_STATE *state, unsigned own, char *command,
                      const char **why)
{
    unsigned wanted;
    *why = "";
    strcpy(command, "/S");
    if (WkRdNative(request, state)) {
        *why = state->system == WK_RD_LATER ? "RDC WinWDM is not for this Windows." :
                                              "Windows itself has what was asked for.";
        return WK_RD_NOTHING;
    }
    wanted = WkRdWanted(request, state);
    if (!wanted) {
        *why = "RDC WinWDM does not offer this WDM level on this Windows.";
        return WK_RD_NOT_AVAILABLE;
    }
    if (state->unknown || (state->installed && state->installed < WK_RD_OLDEST)) {
        *why = state->unknown ? "The record of an installed RDC WinWDM cannot be read." :
                                "The installed RDC WinWDM is too old to be upgraded. Remove it first.";
        return WK_RD_BLOCKED;
    }
    if (!state->installed && !state->unfinished && state->restart) {
        *why = "RDC WinWDM was removed. Restart Windows before it is installed again.";
        return WK_RD_BUSY;
    }
    if (request->kmdf && (state->kmdf == WK_RD_KMDF_MS19 || state->kmdf == WK_RD_KMDF_OTHER)) {
        *why = state->kmdf == WK_RD_KMDF_OTHER ? "The KMDF framework that is chosen is none that RDC WinWDM knows." :
            "Microsoft's KMDF 1.9 is chosen in RDC WinWDM; it does not run KMDF 1.11 drivers.";
        return WK_RD_BLOCKED;
    }
    if (request->kmdf && state->wizard && state->system == WK_RD_NT4 && state->kmdf == WK_RD_KMDF_NONE) {
        *why = "RDC WinWDM was installed with nt3-4\\SETUP.EXE, which has no KMDF framework for Windows NT 4.0.";
        return WK_RD_BLOCKED;
    }
    if (state->installed >= own && WkRdHeld(request, state)) {
        if (state->restart) *why = "Windows has not been restarted since RDC WinWDM was installed or changed.";
        return state->restart ? WK_RD_RESTART : WK_RD_READY;
    }
    if (state->installed > own) {
        *why = state->unfinished ? "A Setup of a newer RDC WinWDM was cut. Run that Setup again." :
                                   "A newer RDC WinWDM is installed without what was asked for. Change it with its own Setup.";
        return WK_RD_BLOCKED;
    }
    if (state->disabled) {
        *why = "The driver host WDMHOST is disabled. Set its start type to System, or Boot if it was that.";
        return WK_RD_BLOCKED;
    }
    if (state->legacy) {
        *why = wkRdLegacy;
        return WK_RD_BLOCKED;
    }
    if (wanted != wkRdSystems[state->system].native &&
        wanted > (state->level ? state->level : wkRdSystems[state->system].base)) {
        if (state->installed && state->limit && wanted > state->limit) {
            *why = state->system == WK_RD_95 ?
                "A setting made by hand in SYSTEM.INI, WdmMaxLevel or WdmApproximate, keeps the WDM level below what was asked for." :
                "The driver host keeps the WDM level below what was asked for: by WdmLevel or IgnoreLevels, because its "
                "last start did not finish, or because it was not made by Setup.";
            return WK_RD_BLOCKED;
        }
        /* The opt-in of the approximate levels, where Setup asks for it. */
        if (wanted >= (state->system == WK_RD_95 ? 0x105u : 0x120u) && !wkRdSystems[state->system].native) strcat(command, " /WDM120");
        strcat(command, wanted == 0x600 ? " /WDM=6.00" : wanted == 0x120 ? " /WDM=1.20" :
                        wanted == 0x110 ? " /WDM=1.10" : " /WDM=1.05");
    }
    if (request->kmdf && state->kmdf == WK_RD_KMDF_NONE) strcat(command, " /KMDF=own");
    if (request->sound && state->system == WK_RD_95 && !state->sound) strcat(command, " /SOUND95=on");
    return -1;
}

/* The answer after a run of Setup that ended with CHILD; STATE was read again. */
static int WkRdAfter(const WK_RD_REQUEST *request, const WK_RD_STATE *state, unsigned own, unsigned long child,
                     const char **why)
{
    *why = "";
    if (child == WK_RD_CHILD_BUSY) {
        *why = "Close the programs of RDC WinWDM or restart Windows, then try again.";
        return WK_RD_BUSY;
    }
    if (child == WK_RD_CHILD_BLOCKED) {
        *why = wkRdLegacy;
        return WK_RD_BLOCKED;
    }
    if (child != WK_RD_CHILD_DONE && child != WK_RD_CHILD_RESTART) {
        *why = "Setup did not finish. Its log says more.";
        return WK_RD_FAILED;
    }
    if (state->installed < own || state->unknown || state->unfinished) {
        *why = "Setup ended well, but RDC WinWDM is not wholly there.";
        return WK_RD_FAILED;
    }
    if (!WkRdHeld(request, state)) {
        if (child == WK_RD_CHILD_RESTART || state->restart) {
            *why = "Restart Windows, then try again.";
            return WK_RD_BUSY;
        }
        *why = "Setup kept a setting of the user's that is below what was asked for.";
        return WK_RD_BLOCKED;
    }
    return child == WK_RD_CHILD_RESTART || state->restart ? WK_RD_RESTART : WK_RD_READY;
}

/* /STATUS answers what the call without it would find. */
static int WkRdStatus(int decided)
{
    return decided < 0 ? WK_RD_NEEDED : decided;
}

/* What the report says beside the two states. */
typedef struct {
    const char *own, *why, *folder;     /* folder: behind why, when it is set */
    int read;                           /* the states are of what is installed */
    int ran;                            /* a Setup ran, and ended with exitCode */
    unsigned long exitCode;
} WK_RD_RESULT;

#define WK_RD_REPORT_SIZE 1024

static void WkRdAdd(char *text, const char *name, const char *value)
{
    strcat(text, name);
    strcat(text, "=");
    strcat(text, value);
    strcat(text, "\r\n");
}

/* VALUE in decimal, with FILL digits at least; SPACE takes 12 characters. */
static const char *WkRdDigits(unsigned long value, int fill, char *space)
{
    int at = 11;
    space[at] = 0;
    do {
        space[--at] = (char)('0' + value % 10);
        value /= 10;
        --fill;
    } while (value || fill > 0);
    return space + at;
}

/* A kit's version (WkRdVersion's number) or a WDM level (0x105) as text. */
static const char *WkRdNumberText(unsigned value, int level, char *space)
{
    char digits[12];
    int shift;
    if (!value) return "none";
    strcpy(space, WkRdDigits(level ? value >> 8 : value >> 24, 1, digits));
    strcat(space, ".");
    strcat(space, WkRdDigits(level ? ((value >> 4) & 15) * 10 + (value & 15) : (value >> 16) & 255, level ? 2 : 1, digits));
    if (!level && value >= WK_RD_KIT_NUMBER(1, 11, 0, 0))
        for (shift = 8; shift >= 0; shift -= 8) {
            strcat(space, ".");
            strcat(space, WkRdDigits((value >> shift) & 255, 1, digits));
        }
    return space;
}

static const char *WkRdInstalledText(const WK_RD_STATE *state, const WK_RD_RESULT *answer, char *space)
{
    if (!answer->read || state->unknown || (state->unfinished && !state->installed)) return "unknown";
    return WkRdNumberText(state->installed, 0, space);
}

/* The report's lines (record 0220, section 5) into TEXT, WK_RD_REPORT_SIZE long. */
static void WkRdReport(char *text, int code, const WK_RD_STATE *before, const WK_RD_STATE *now,
                       const WK_RD_RESULT *answer)
{
    char space[28], digits[12];
    int known = answer->read && !now->unknown;
    text[0] = 0;
    WkRdAdd(text, "Report", "1");
    WkRdAdd(text, "Setup", answer->own);
    WkRdAdd(text, "Windows", wkRdSystems[now->system].name);
    WkRdAdd(text, "Result", WkRdDigits((unsigned long)code, 1, digits));
    WkRdAdd(text, "Name", wkRdNames[code]);
    strcat(text, "Reason=");
    strcat(text, answer->why);
    if (answer->folder) {
        strcat(text, " ");
        strcat(text, answer->folder);
        strcat(text, ".");
    }
    strcat(text, "\r\n");
    WkRdAdd(text, "Before", WkRdInstalledText(before, answer, space));
    WkRdAdd(text, "Installed", WkRdInstalledText(now, answer, space));
    WkRdAdd(text, "Changed", answer->ran ? "1" : "0");
    WkRdAdd(text, "Native", WkRdNumberText(wkRdSystems[now->system].native, 1, space));
    WkRdAdd(text, "WDM", !known ? "unknown" : now->level ? WkRdNumberText(now->level, 1, space) : "none");
    WkRdAdd(text, "KMDF", !known ? "unknown" : wkRdKmdf[now->kmdf]);
    WkRdAdd(text, "Sound", !known ? "unknown" : now->system != WK_RD_95 || now->sound ? "1" : "0");
    WkRdAdd(text, "Restart", code == WK_RD_RESTART || now->restart ? "1" : "0");
    WkRdAdd(text, "SetupExit", answer->ran ? WkRdDigits(answer->exitCode, 1, digits) : "");
    WkRdAdd(text, "End", "1");
}

/* DESKTOP.VER: the version in its first line, and whether the last phase it
 * names is "placed" (desktop.nsi, ReadDesktopReceipt). */
static unsigned WkRdReceipt(const char *text, size_t n, int *placed)
{
    unsigned version = 0, line = 0;
    size_t at = 0, end;
    *placed = 0;
    for (; at < n; at = end + 1) {
        const char *phase = NULL;
        size_t cr;
        for (end = at; end < n && text[end] != '\n'; ++end) ;
        if (end == n) break;                    /* a line cut short */
        cr = end > at && text[end - 1] == '\r' ? end - 1 : end;
        /* Setup puts a line feed alone before each line it adds. */
        if (cr == end) {
            if (line < 2) return 0;
            continue;
        }
        if (!line) {
            version = WkRdVersion(text + at, cr - at);
            if (!version) return 0;
        } else if (line == 1) phase = text + at;
        else if (cr - at > 2 && text[at] == 'P' && text[at + 1] == '=') phase = text + at + 2;
        if (phase) {
            size_t length = (size_t)(text + cr - phase);
            if (length == 6 && !memcmp(phase, "placed", 6)) *placed = 1;
            else if (length == 7 && !memcmp(phase, "pending", 7)) *placed = 0;
            else if (line == 1) return 0;
        }
        ++line;
    }
    return line > 1 ? version : 0;
}

/* Whether two folders are the same one, in whatever spelling (WkRdPlace). */
typedef int (*WK_RD_SAME)(const char *, const char *);

/* ".", ".." and a second backslash go, as Windows reads the name. */
static void WkRdDots(char *path)
{
    char *in = path, *out = path;
    while (*in) {
        if (*in == '\\' && in[1] == '\\' && in != path) ++in;
        else if (*in == '\\' && in[1] == '.' && (!in[2] || in[2] == '\\')) in += 2;
        else if (*in == '\\' && in[1] == '.' && in[2] == '.' && (!in[3] || in[3] == '\\')) {
            in += 3;
            while (out > path + 2 && *--out != '\\') ;
        } else *out++ = *in++;
    }
    *out = 0;
}

/* A name of a [rename] line: Setup's mark in the Windows folder, or the kit's
 * folder or anything in it. */
static int WkRdOurs(const char *name, size_t n, const char *windows, const char *folder, WK_RD_SAME same)
{
    char path[260], mark[12] = "";
    size_t i;
    while (n && (*name == ' ' || *name == '\t')) ++name, --n;
    while (n && (name[n - 1] == ' ' || name[n - 1] == '\t')) --n;
    if (n >= sizeof(path)) return 0;            /* Windows takes no longer one */
    memcpy(path, name, n);
    path[n] = 0;
    WkRdDots(path);
    n = strlen(path);
    for (i = n; i > 2; --i) {
        char c = path[i];
        if (c && c != '\\') continue;
        if (c && n - i == 11) memcpy(mark, path + i, 12);
        path[i] = 0;
        if (same(path, folder)) return 1;
        if (c && n - i == 11 && WkRdSame(mark, "\\WINWDM.RSN", 11) && same(path, windows)) return 1;
        path[i] = c;
    }
    return 0;
}

/* WININIT.INI as it is on the disk: whether its [rename] section names
 * Setup's mark or a file of the kit's folder, on either side of a line. */
static int WkRdPending(const char *text, size_t n, const char *windows, const char *folder, WK_RD_SAME same)
{
    size_t at = 0, end, i;
    int in = 0;
    for (; at < n; at = end + 1) {
        for (end = at; end < n && text[end] != '\r' && text[end] != '\n'; ++end) ;
        while (at < end && (text[at] == ' ' || text[at] == '\t')) ++at;
        if (at < end && text[at] == '[') in = end - at >= 8 && WkRdSame(text + at, "[rename]", 8);
        else if (in && at < end && text[at] != ';') {
            for (i = at; i < end && text[i] != '='; ++i) ;
            if (WkRdOurs(text + at, i - at, windows, folder, same)) return 1;
            if (i < end && WkRdOurs(text + i + 1, end - i - 1, windows, folder, same)) return 1;
        }
    }
    return 0;
}

#endif
