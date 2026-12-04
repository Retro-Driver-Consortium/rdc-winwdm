/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../gui/setup_levels.h"

static void check_system(unsigned long version, const char *service_pack, const char *native)
{
    const WK_SETUP_POLICY *policy = WkSetupNtPolicy(version, service_pack);
    WK_SETUP_CHOICES choice;

    assert(!strcmp(policy->native, native));
    assert(policy->wdmDefault == 0x110 && policy->ndisDefault == 0x501);
    assert(!strcmp(policy->wdmStates, "OOOA") && !strcmp(policy->ndisStates, "OO"));
    assert(WkSetupParse("/S /NDIS /NDISLEVEL=5.0", &choice, 1, policy));
    assert(choice.ndis == 0x500);
}

int main(void)
{
    const WK_SETUP_POLICY *policy = WkSetupNtPolicy(3, "");
    WK_SETUP_CHOICES choice;
    const char *invalid[] = {
        "/S /WDM=1.30", "/S /WDM=6.0", "/S /WDM=1.20",
        "/S /WDM=1.10 /WDM=6.0", "/S /WDM=",
        "/S /NDIS /NDISLEVEL=4.1", "/S /NDIS /NDISLEVEL=",
        "/S /NDISLEVEL=5.0 /NDIS /NDISLEVEL=5.1", "/S /NDIS51=SERVICE"
    };
    WK_SETUP_POLICY unavailable = *policy;
    unsigned i;

    const char *nt3 = "This system: WDM none, NDIS 3.0 (Windows NT 3.1)";
    const char *nt4 = "This system: WDM none, NDIS 4.0 (Windows NT 4.0/95 OSR2)";
    const char *nt4sp3 = "This system: WDM none, NDIS 4.1 (Windows NT 4.0 SP3/98)";
    assert(!strcmp(WK_NDIS_STATES_WIN98SE, "OO"));
    assert(!strcmp(WK_NDIS_STATES_WINME, "OO"));
    assert(!strcmp(WK_NDIS_STATES_WIN2000, "OO"));
    assert(WK_DEFAULT_NDIS_WIN98SE == 0x500 && WK_DEFAULT_NDIS_WINME == 0x500 &&
           WK_DEFAULT_NDIS_WIN2000 == 0x500);
    unavailable.ndisStates = "GG";
    assert(!WkSetupWpaOffered(&unavailable));
    assert(WkSetupWpaOffered(policy));
    assert(WkSetupWpaDefault(policy->ndisDefault));
    assert(WkSetupWpaDefault(setupNdis[1].value));
    assert(!WkSetupWpaDefault(setupNdis[0].value));
    assert(!WkSetupWpaDefault(0));
    assert(WkSetupParse("/S /NDIS", &choice, 1, policy));
    assert(WkSetupComponents(&choice, 0, 0, 0, 1));
    assert(choice.network && !choice.wireless);
    check_system(0x02100103UL, "", nt3);
    check_system(0x04213303UL, "Service Pack 5", nt3);
    check_system(0x05650004UL, "", nt4);
    check_system(0x05650004UL, "Service Pack 2", nt4);
    check_system(0x05650004UL, "Service Pack 3", nt4sp3);
    check_system(0x05650004UL, "Service Pack 6a", nt4sp3);
    assert(!strcmp(setupWdm[1].label, "WDM 1.05 (Windows Me)"));
    assert(!strcmp(setupNdis[0].label, "NDIS 5.0 (Windows 98 SE/Me/2000)"));
    assert(WkSetupParse("", &choice, 1, policy));
    assert(!choice.wdm && !choice.ndis && !choice.network && !choice.approximate);
    assert(WkSetupParse("/s /wdm=1.0", &choice, 1, policy));
    assert(choice.wdm == 0x100 && choice.silent && !choice.ndis);
    assert(WkSetupParse("/S /WDM=1.05", &choice, 1, policy) && choice.wdm == 0x105);
    assert(WkSetupParse("/S /WDM120", &choice, 1, policy) && !choice.wdm && choice.approximate);
    assert(WkSetupParse("/S /WDM=1.20\t/NDISLEVEL=5.0 /WDM120 /NDIS", &choice, 1, policy));
    assert(choice.wdm == 0x120 && choice.ndis == 0x500 && choice.approximate && choice.network);
    assert(WkSetupParse("/S /NDIS /NDISLEVEL=5.1", &choice, 1, policy) && choice.ndis == 0x501);
    assert(!WkSetupParse("/S /NDIS /NDISLEVEL=5.1", &choice, 0, policy));
    for (i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i)
        assert(!WkSetupParse(invalid[i], &choice, 1, policy));
    assert(!WkSetupParse("/BADSWITCH /s", &choice, 1, policy) && choice.silent);
    assert(!WkSetupParse("/TOO_LONG_FOR_A_REPORTED_LEVEL_SWITCH\t/S", &choice, 1, policy) &&
           choice.silent);
    assert(!WkSetupParse("/BADSWITCH /SILENT", &choice, 1, policy) && !choice.silent);
    assert(WkSetupParse("/S /NDISLEVEL=5.1", &choice, 1, policy));
    assert(!WkSetupComponents(&choice, 0, 0, 0, 1));
    assert(WkSetupComponents(&choice, 1, 1, 1, 1));
    assert(choice.network && choice.wireless && choice.ndis == 0x501);
    assert(WkSetupParse("/S /REMOVE-NDIS", &choice, 1, policy));
    assert(!WkSetupComponents(&choice, 0, 0, 0, 1));
    assert(WkSetupComponents(&choice, 1, 1, 1, 1));
    assert(!choice.network && !choice.wireless);
    assert(WkSetupParse("/S /REMOVE-WPA", &choice, 1, policy));
    assert(WkSetupComponents(&choice, 1, 1, 1, 1));
    assert(choice.network && !choice.wireless);
    assert(!WkSetupParse("/S /NDIS /REMOVE-NDIS", &choice, 1, policy));
    assert(!WkSetupParse("/S /WPA /REMOVE-WPA", &choice, 1, policy));
    assert(WkSetupParse("/S /WPA", &choice, 1, policy));
    assert(!WkSetupComponents(&choice, 1, 1, 0, 0));
    assert(!WkSetupComponents(&choice, 1, 0, 0, 1));
    assert(WkSetupComponents(&choice, 1, 1, 0, 1) && choice.wireless);
    puts("NT3 installer level and maintenance choices passed");
    return 0;
}
