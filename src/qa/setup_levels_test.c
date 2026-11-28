/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../gui/setup_levels.h"

int main(void)
{
    WK_SETUP_CHOICES choice;
    const char *invalid[] = {
        "/S /WDM=1.30", "/S /WDM=6.0", "/S /WDM=1.20",
        "/S /WDM=1.10 /WDM=6.0", "/S /WDM=", "/S /NDISLEVEL=5.1",
        "/S /NDIS /NDISLEVEL=4.1", "/S /NDIS /NDISLEVEL=",
        "/S /NDISLEVEL=5.0 /NDIS /NDISLEVEL=5.1", "/S /NDIS51=SERVICE"
    };
    unsigned i;
    assert(WK_DEFAULT_WDM_NT3 == 0x110 && WK_DEFAULT_NDIS_NT3 == 0x501);
    assert(!strcmp(WK_NATIVE_NT3, "This system: WDM none, NDIS 3.0 (Windows NT 3.1)"));
    assert(!strcmp(setupWdm[1].label, "WDM 1.05 (Windows Me)"));
    assert(!strcmp(setupNdis[0].label, "NDIS 5.0 (Windows 98 SE/Me/2000)"));
    assert(WkSetupParse("", &choice, 1));
    assert(!choice.wdm && !choice.ndis && !choice.network && !choice.approximate);
    assert(WkSetupParse("/s /wdm=1.0", &choice, 1));
    assert(choice.wdm == 0x100 && choice.silent && !choice.ndis);
    assert(WkSetupParse("/S /WDM=1.05", &choice, 1) && choice.wdm == 0x105);
    assert(WkSetupParse("/S /WDM120", &choice, 1) && !choice.wdm && choice.approximate);
    assert(WkSetupParse("/S /WDM=1.20\t/NDISLEVEL=5.0 /WDM120 /NDIS", &choice, 1));
    assert(choice.wdm == 0x120 && choice.ndis == 0x500 && choice.approximate && choice.network);
    assert(WkSetupParse("/S /NDIS /NDISLEVEL=5.1", &choice, 1) && choice.ndis == 0x501);
    assert(!WkSetupParse("/S /NDIS /NDISLEVEL=5.1", &choice, 0));
    for (i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i)
        assert(!WkSetupParse(invalid[i], &choice, 1));
    assert(!WkSetupParse("/BADSWITCH /s", &choice, 1) && choice.silent);
    assert(!WkSetupParse("/TOO_LONG_FOR_A_REPORTED_LEVEL_SWITCH\t/S", &choice, 1) &&
           choice.silent);
    assert(!WkSetupParse("/BADSWITCH /SILENT", &choice, 1) && !choice.silent);
    puts("NT3 installer level choices passed");
    return 0;
}
