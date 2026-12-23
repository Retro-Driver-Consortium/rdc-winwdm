/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../gui/setup_levels.h"

static void check_system(unsigned long version, const char *service_pack, const char *native)
{
    const WK_SETUP_POLICY *policy = WkSetupNtPolicy(version, service_pack);
    WK_SETUP_CHOICES choice;

    assert(!strcmp(policy->native, native));
    assert(policy->wdmDefault == 0x110);
    assert(!strcmp(policy->wdmStates, "OOOAA"));
    assert(WkSetupParse("/S /WDM=1.10", &choice, policy));
    assert(choice.wdm == 0x110 && choice.silent);
}

static void check_wizard_systems(void)
{
    static const unsigned long allowed[] = {
        0x01ff0a03UL, 0x03203203UL, 0x04213303UL, 0x05650004UL
    };
    static const unsigned long refused[] = {
        0x00000303UL, 0x00000104UL, 0x08930005UL, 0x0a280105UL, 0x0ece0205UL,
        0x17700006UL, 0x80000a03UL, 0x80003303UL, 0x80000004UL, 0x80000a04UL, 0x80005a04UL
    };
    unsigned i;

    for (i = 0; i < sizeof(allowed)/sizeof(allowed[0]); ++i)
        assert(WkSetupNtWizardSupported(allowed[i]));
    for (i = 0; i < sizeof(refused)/sizeof(refused[0]); ++i)
        assert(!WkSetupNtWizardSupported(refused[i]));
}

int main(void)
{
    const WK_SETUP_POLICY *policy = WkSetupNtPolicy(3, "");
    WK_SETUP_CHOICES choice;
    const char *invalid[] = {
        "/S /WDM=1.30", "/S /WDM=6.0", "/S /WDM=1.20",
        "/S /WDM=1.10 /WDM=6.0", "/S /WDM=",
        "/S /WDM=6.00", "/S /WDM120 /WDM=6.01",
    };
    WK_SETUP_POLICY unavailable = *policy;
    unsigned i;

    const char *nt3 = "This system: WDM none";
    const char *nt4 = "This system: WDM none";
    const char *nt4sp3 = "This system: WDM none";
    check_wizard_systems();
    /* WDM 6.00 over a ceiling that remains: only an explicit request repairs. */
    assert(WkSetupWdmRepair(1, 1, 0x600, 2, 0x120));
    assert(!WkSetupWdmRepair(1, 0, 0x600, 2, 0x120));
    assert(!WkSetupWdmRepair(1, 1, 0x600, 2, 0));
    assert(!WkSetupWdmRepair(1, 1, 0x600, 1, 0x120));
    assert(!WkSetupWdmRepair(1, 1, 0x120, 2, 0x120));
    assert(!WkSetupWdmRepair(0, 1, 0x600, 2, 0x120));

    check_system(0x02100103UL, "", nt3);
    check_system(0x04213303UL, "Service Pack 5", nt3);
    check_system(0x05650004UL, "", nt4);
    check_system(0x05650004UL, "Service Pack 2", nt4);
    check_system(0x05650004UL, "Service Pack 3", nt4sp3);
    check_system(0x05650004UL, "Service Pack 6a", nt4sp3);
    assert(!strcmp(setupWdm[1].label, "WDM 1.05 (Windows Me)"));
    assert(WkSetupParse("", &choice, policy));
    assert(!choice.wdm && !choice.silent && !choice.approximate);
    assert(WkSetupParse("/s /wdm=1.0", &choice, policy));
    assert(choice.wdm == 0x100 && choice.silent);
    assert(WkSetupParse("/S /WDM=1.05", &choice, policy) && choice.wdm == 0x105);
    assert(WkSetupParse("/S /WDM120", &choice, policy) && !choice.wdm && choice.approximate);
    assert(WkSetupParse("/S /WDM=1.20\t/WDM120", &choice, policy));
    assert(choice.wdm == 0x120 && choice.approximate);
    for (i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i)
        assert(!WkSetupParse(invalid[i], &choice, policy));
    assert(!WkSetupParse("/BADSWITCH /s", &choice, policy) && choice.silent);
    assert(!WkSetupParse("/TOO_LONG_FOR_A_REPORTED_LEVEL_SWITCH\t/S", &choice, policy) &&
           choice.silent);
    assert(!WkSetupParse("/BADSWITCH /SILENT", &choice, policy) && !choice.silent);
    assert(!strcmp(setupWdm[4].label, "WDM 6.00 (Windows 7)"));
    assert(WkSetupParse("/S /wdm=6.0 /WDM120", &choice, policy) && choice.wdm == 0x600);
    assert(WkSetupParse("/S /WDM120 /WDM=6.00", &choice, policy) && choice.wdm == 0x600);
    assert(WkSetupParse("/S /WDM120 /WDM=6.00", &choice, WkSetupNtPolicy(5, "")));
    assert(choice.wdm == 0x600 && choice.approximate);
    assert(!WkSetupParse("/S /WDM=6.00", &choice, WkSetupNtPolicy(0x0105, "")));
    assert(!WkSetupParse("/S /WDM=6.00", &choice, WkSetupNtPolicy(6, "")));
    assert(!WkSetupParse("/S /WDM=6.00", &choice, WkSetupNtPolicy(0x0106, "")));
    unavailable.wdmStates = "OOOAG";
    assert(!WkSetupParse("/S /WDM120 /WDM=6.00", &choice, &unavailable));
    /* The KMDF component's switches (record 0101, NT 3.x amendment). */
    assert(WkSetupParse("/S", &choice, policy) && !choice.kmdf);
    assert(WkSetupParse("/S /kmdf=own", &choice, policy) && choice.kmdf == 1);
    assert(WkSetupParse("/KMDF=NONE /S", &choice, policy) && choice.kmdf == 2 && choice.silent);
    assert(WkSetupParse("/remove-kmdf", &choice, policy) && choice.kmdf == 3);
    assert(!WkSetupParse("/KMDF=own /KMDF=none", &choice, policy));
    assert(!WkSetupParse("/KMDF=own /REMOVE-KMDF", &choice, policy));
    assert(!WkSetupParse("/KMDF=1.9", &choice, policy));
    assert(!WkSetupParse("/KMDF=ownx", &choice, policy));
    assert(!WkSetupParse("/KMDF", &choice, policy));
    assert(!WkSetupParse("/REMOVE-KMDFX", &choice, policy));
    /* Uninstall removes nothing for the Windows 95 sound switch (record 0049). */
    {
        static const char *const refused[] = {
            "/SOUND95=off", "/S /sound95=ON", "/SOUND95", "/S\t/SOUND95=x", "\"/SOUND95=off\" /S",
            "/S /SOUND\"95=off", "/D=C:\\W /SOUND95=0", "/Winmm95Test", "/WINMM95TEST=0 /S", "/Winmm95Test=9"
        };
        static const char *const removes[] = { "", "/cleanup", "/S", "/SOUND9", "SOUND95=off", "/SOUND 95", "/Winmm95" };
        for (i = 0; i < sizeof(refused)/sizeof(refused[0]); ++i) assert(WkRemoveRefused(refused[i]));
        for (i = 0; i < sizeof(removes)/sizeof(removes[0]); ++i) assert(!WkRemoveRefused(removes[i]));
    }
    puts("NT3 installer level and maintenance choices passed");
    return 0;
}
