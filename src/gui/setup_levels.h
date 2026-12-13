/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_LEVELS_H
#define WK_SETUP_LEVELS_H

typedef struct { unsigned value; const char *version, *label; } WK_SETUP_LEVEL;
#include "setup_level_data.h"

typedef struct {
    const char *native, *wdmStates, *ndisStates;
    unsigned wdmDefault, ndisDefault;
} WK_SETUP_POLICY;

#define WK_SETUP_ROW(system) { WK_NATIVE_##system, WK_WDM_STATES_##system, \
                               WK_NDIS_STATES_##system, WK_DEFAULT_WDM_##system, \
                               WK_DEFAULT_NDIS_##system }

static __inline int WkSetupIsNt4(unsigned long version)
{
    return (version & 0x8000ffffUL) == 4;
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
    static const WK_SETUP_POLICY later = { WK_NATIVE_WIN2000, "GGOAG", WK_NDIS_STATES_WIN2000,
                                            WK_DEFAULT_WDM_WIN2000, WK_DEFAULT_NDIS_WIN2000 };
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
#define WK_NDIS_CHOICES (sizeof(setupNdis)/sizeof(setupNdis[0]))

typedef struct {
    unsigned wdm, ndis;
    int silent, approximate, network, wireless, removeNetwork, removeWireless;
} WK_SETUP_CHOICES;

static __inline int WkSetupAllowed(char state, int optIn)
{
    return state == 'O' || (state == 'A' && optIn);
}

static __inline int WkSetupWpaOffered(const WK_SETUP_POLICY *policy)
{
    return WkSetupAllowed(policy->ndisStates[0], 0) || WkSetupAllowed(policy->ndisStates[1], 0);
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
 * levels after the component switches so their order is immaterial. */
static __inline int WkSetupParse(const char *cmd, WK_SETUP_CHOICES *choices, int haveNdis,
                                 const WK_SETUP_POLICY *policy)
{
    const char *end;
    char arg[32], wdm[32], ndis[32];
    unsigned n, i;
    int valid = 1;
    choices->wdm = choices->ndis = 0;
    choices->silent = choices->approximate = choices->network = 0;
    choices->wireless = choices->removeNetwork = choices->removeWireless = 0;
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
        else if (WkSetupToken(arg, "/WPA") && n == 4 && haveNdis) choices->wireless = 1;
        else if (WkSetupToken(arg, "/REMOVE-NDIS") && n == 12 && haveNdis) choices->removeNetwork = 1;
        else if (WkSetupToken(arg, "/REMOVE-WPA") && n == 11 && haveNdis) choices->removeWireless = 1;
        else if (WkSetupToken(arg, "/WDM=") && n > 5 && !wdm[0]) {
            for (i = 5; i <= n; ++i) wdm[i - 5] = arg[i];
        } else if (WkSetupToken(arg, "/NDISLEVEL=") && n > 11 && !ndis[0]) {
            for (i = 11; i <= n; ++i) ndis[i - 11] = arg[i];
        } else valid = 0;
    }
    if (!valid) return 0;
    if (wdm[0]) {
        choices->wdm = WkSetupLevel(wdm, setupWdm, WK_WDM_CHOICES,
                                    policy->wdmStates, choices->approximate);
        if (!choices->wdm) return 0;
    }
    if (ndis[0]) {
        choices->ndis = WkSetupLevel(ndis, setupNdis, WK_NDIS_CHOICES, policy->ndisStates, 0);
        if (!choices->ndis) return 0;
    }
    return !(choices->removeNetwork && (choices->network || choices->wireless || choices->ndis)) &&
           !(choices->removeWireless && choices->wireless);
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

static __inline int WkSetupComponents(WK_SETUP_CHOICES *choices, int maintenance,
                                      int installedNdis, int installedWpa, int haveWpa)
{
    if ((!maintenance && (choices->removeNetwork || choices->removeWireless)) ||
        (!haveWpa && (choices->wireless || choices->removeWireless))) return 0;
    if (installedNdis && !choices->removeNetwork) choices->network = 1;
    if (installedWpa && !choices->removeWireless && choices->network) choices->wireless = 1;
    return (!choices->wireless && !choices->ndis) || choices->network;
}
#endif
