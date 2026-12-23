/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_LEVELS_H
#define WK_SETUP_LEVELS_H

typedef struct { unsigned value; const char *version, *label; } WK_SETUP_LEVEL;
#include "setup_level_data.h"

typedef struct {
    const char *native, *wdmStates;
    unsigned wdmDefault;
} WK_SETUP_POLICY;

#define WK_SETUP_ROW(system) { WK_NATIVE_##system, WK_WDM_STATES_##system, \
                               WK_DEFAULT_WDM_##system }

static __inline int WkSetupIsNt4(unsigned long version)
{
    return (version & 0x8000ffffUL) == 4;
}

static __inline int WkSetupNtWizardSupported(unsigned long version)
{
    /* GetVersion sets bit 31 for both Win32s and Windows 9x. */
    unsigned long system = version & 0x8000ffffUL;
    return system == 0x0a03UL || system == 0x3203UL ||
           system == 0x3303UL || WkSetupIsNt4(version);
}

static __inline const WK_SETUP_POLICY *WkSetupNtPolicy(unsigned long version,
                                                       const char *servicePack)
{
    static const WK_SETUP_POLICY nt3 = WK_SETUP_ROW(NT3);
    static const WK_SETUP_POLICY nt4 = WK_SETUP_ROW(NT4);
    static const WK_SETUP_POLICY nt4sp3 = WK_SETUP_ROW(NT4SP3);
    static const WK_SETUP_POLICY win2000 = WK_SETUP_ROW(WIN2000);
    const char *prefix = "Service Pack ";
    unsigned pack = 0;
    /* The legacy wizard has no native-machine probe or WKS600 staging. */
    static const WK_SETUP_POLICY later = { WK_NATIVE_WIN2000, "GGOAG",
                                            WK_DEFAULT_WDM_WIN2000 };
    if ((version & 0x8000ffffUL) == 5) return &win2000;
    if (!(version & 0x80000000UL) && (version & 0xffUL) >= 5) return &later;
    if (!WkSetupIsNt4(version)) return &nt3;
    while (*prefix)
        if (*servicePack++ != *prefix++) return &nt4;
    while (*servicePack >= '0' && *servicePack <= '9') {
        pack = pack * 10 + (*servicePack++ - '0');
        if (pack >= 3) return &nt4sp3;
    }
    return &nt4;
}
#undef WK_SETUP_ROW

#define WK_WDM_CHOICES (sizeof(setupWdm)/sizeof(setupWdm[0]))

/* kmdf: 0 no KMDF switch, 1 /KMDF=own, 2 /KMDF=none, 3 /REMOVE-KMDF
 * (WK_KMDF_SWITCH_* of kmdfnt3.h; the component on NT 3.1 to 3.51). */
typedef struct {
    unsigned wdm;
    int silent, approximate, kmdf;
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
    if (arg[0] == '1' && arg[1] == '.' && arg[2] == '0' && !arg[3]) arg = "1.00";
    if (arg[0] == '6' && arg[1] == '.' && arg[2] == '0' && !arg[3]) arg = "6.00";
    for (i = 0; i < count; ++i) {
        const char *a = arg, *b = options[i].version;
        while (*a && *a == *b) { ++a; ++b; }
        if (!*a && !*b && WkSetupAllowed(states[i], optIn)) return options[i].value;
    }
    return 0;
}

/* WinMain receives the arguments without the executable name. Resolve
 * levels after the approximate switch so their order is immaterial. */
static __inline int WkSetupParse(const char *cmd, WK_SETUP_CHOICES *choices,
                                 const WK_SETUP_POLICY *policy)
{
    const char *end;
    char arg[32], wdm[32];
    unsigned n, i;
    int valid = 1;
    choices->wdm = 0;
    choices->silent = choices->approximate = choices->kmdf = 0;
    wdm[0] = 0;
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
        /* One KMDF switch at most, whole words only (as setup_kmdf.nsh). */
        else if (WkSetupToken(arg, "/KMDF=OWN") && n == 9 && !choices->kmdf) choices->kmdf = 1;
        else if (WkSetupToken(arg, "/KMDF=NONE") && n == 10 && !choices->kmdf) choices->kmdf = 2;
        else if (WkSetupToken(arg, "/REMOVE-KMDF") && n == 12 && !choices->kmdf) choices->kmdf = 3;
        else if (WkSetupToken(arg, "/WDM=") && n > 5 && !wdm[0]) {
            for (i = 5; i <= n; ++i) wdm[i - 5] = arg[i];
        } else valid = 0;
    }
    if (!valid) return 0;
    if (wdm[0]) {
        choices->wdm = WkSetupLevel(wdm, setupWdm, WK_WDM_CHOICES,
                                    policy->wdmStates, choices->approximate);
        if (!choices->wdm) return 0;
    }
    return 1;
}

/* Whether the command line names the Windows 95 sound switch, or its test
 * form of earlier kits, with any value and quotes aside: Uninstall then
 * removes nothing (record 0049). */
static __inline int WkRemoveRefused(const char *cmd)
{
    static const char *const names[2] = { "/SOUND95", "/WINMM95TEST" };
    int i;
    for (; *cmd; ++cmd)
        for (i = 0; i < 2; ++i) {
            const char *at = cmd, *name = names[i];
            for (; *name; ++at) {
                char c = *at;
                if (c == '"') continue;
                if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
                if (c != *name) break;
                ++name;
            }
            if (!*name) return 1;
        }
    return 0;
}

/* WDM 6.00 is the opt-in value 2 with no WdmMaxLevel. An explicit 6.00 in
 * maintenance (the switch or a click) over an installed 6.00 whose
 * WdmMaxLevel remains asks for the change again, which clears that ceiling;
 * unrelated maintenance keeps what is there. */
static __inline int WkSetupWdmRepair(int maintenance, int explicitWdm, unsigned wdm,
                                     unsigned currentApproximate, unsigned ceiling)
{
    return maintenance && explicitWdm && wdm == 0x600 && currentApproximate == 2 && ceiling != 0;
}
#endif
