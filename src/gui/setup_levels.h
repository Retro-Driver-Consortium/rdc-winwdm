/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_LEVELS_H
#define WK_SETUP_LEVELS_H

typedef struct { unsigned value; const char *version, *label; } WK_SETUP_LEVEL;
#include "setup_level_data.h"

#define WK_WDM_CHOICES (sizeof(setupWdm)/sizeof(setupWdm[0]))
#define WK_NDIS_CHOICES (sizeof(setupNdis)/sizeof(setupNdis[0]))

typedef struct {
    unsigned wdm, ndis;
    int silent, approximate, network;
} WK_SETUP_CHOICES;

static __inline int WkSetupAllowed(char state, int optIn)
{
    return state == 'O' || (state == 'A' && optIn);
}

static __inline int WkSetupToken(const char *arg, const char *text)
{
    while (*text) {
        char c = *arg++;
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (c != *text++) return 0;
    }
    return 1;
}

static __inline unsigned WkSetupLevel(const char *arg, const WK_SETUP_LEVEL *options,
                                     unsigned count, const char *states, int optIn)
{
    unsigned i;
    for (i = 0; i < count; ++i) {
        const char *a = arg, *b = options[i].version;
        if (options[i].value == 0x100 && arg[0] == '1' && arg[1] == '.' &&
            arg[2] == '0' && !arg[3] && WkSetupAllowed(states[i], optIn)) return options[i].value;
        while (*a && *a == *b) { ++a; ++b; }
        if (!*a && !*b && WkSetupAllowed(states[i], optIn)) return options[i].value;
    }
    return 0;
}

/* WinMain receives the arguments without the executable name. Resolve
 * levels after the component switches so their order is immaterial. */
static __inline int WkSetupParse(const char *cmd, WK_SETUP_CHOICES *choices, int haveNdis)
{
    const char *end;
    char arg[32], wdm[32], ndis[32];
    unsigned n, i;
    int valid = 1;
    choices->wdm = choices->ndis = 0;
    choices->silent = choices->approximate = choices->network = 0;
    wdm[0] = ndis[0] = 0;
    /* Even on error, find a trailing /S before the caller reports it. */
    while (*cmd) {
        if (*cmd == ' ' || *cmd == '\t') { ++cmd; continue; }
        for (end = cmd; *end && *end != ' ' && *end != '\t'; ++end) ;
        if ((unsigned)(end - cmd) >= sizeof(arg)) {
            valid = 0;
            cmd = end;
            continue;
        }
        for (n = 0; cmd != end; ++cmd) arg[n++] = *cmd;
        arg[n] = 0;
        if (WkSetupToken(arg, "/S") && n == 2) choices->silent = 1;
        else if (WkSetupToken(arg, "/WDM120") && n == 7) choices->approximate = 1;
        else if (WkSetupToken(arg, "/NDIS") && n == 5 && haveNdis) choices->network = 1;
        else if (WkSetupToken(arg, "/WDM=") && n > 5 && !wdm[0]) {
            for (i = 5; i <= n; ++i) wdm[i - 5] = arg[i];
        } else if (WkSetupToken(arg, "/NDISLEVEL=") && n > 11 && !ndis[0]) {
            for (i = 11; i <= n; ++i) ndis[i - 11] = arg[i];
        } else valid = 0;
    }
    if (!valid) return 0;
    if (wdm[0]) {
        choices->wdm = WkSetupLevel(wdm, setupWdm, WK_WDM_CHOICES,
                                    WK_WDM_STATES_NT3, choices->approximate);
        if (!choices->wdm) return 0;
    }
    if (ndis[0]) {
        choices->ndis = WkSetupLevel(ndis, setupNdis, WK_NDIS_CHOICES, WK_NDIS_STATES_NT3, 0);
        if (!choices->ndis || !choices->network) return 0;
    }
    return 1;
}
#endif
