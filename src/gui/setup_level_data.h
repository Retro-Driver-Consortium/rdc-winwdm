/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Generated from levels.json by gen_levels.py.
 */
#define WK_NATIVE_WIN95 "This system: WDM none, NDIS 3.1 (Windows for Workgroups 3.11/95)"
#define WK_WDM_STATES_WIN95 "OAAAA"
#define WK_NDIS_STATES_WIN95 "OOO"
#define WK_DEFAULT_WDM_WIN95 0x100
#define WK_DEFAULT_NDIS_WIN95 0x501
#define WK_NATIVE_WIN95R2 "This system: WDM none, NDIS 4.0 (Windows NT 4.0/95 OSR2)"
#define WK_WDM_STATES_WIN95R2 "OAAAA"
#define WK_NDIS_STATES_WIN95R2 "OOO"
#define WK_DEFAULT_WDM_WIN95R2 0x100
#define WK_DEFAULT_NDIS_WIN95R2 0x501
#define WK_NATIVE_WIN98 "This system: WDM 1.00 (Windows 98), NDIS 4.1 (Windows NT 4.0 SP3/98)"
#define WK_WDM_STATES_WIN98 "OGGAA"
#define WK_NDIS_STATES_WIN98 "OGG"
#define WK_DEFAULT_WDM_WIN98 0x100
#define WK_DEFAULT_NDIS_WIN98 0
#define WK_NATIVE_WIN98SE "This system: WDM 1.00 (Windows 98), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WIN98SE "OGGAA"
#define WK_NDIS_STATES_WIN98SE "OOG"
#define WK_DEFAULT_WDM_WIN98SE 0x100
#define WK_DEFAULT_NDIS_WIN98SE 0x500
#define WK_NATIVE_WINME "This system: WDM 1.05 (Windows Me), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WINME "GOGAA"
#define WK_NDIS_STATES_WINME "OOG"
#define WK_DEFAULT_WDM_WINME 0x105
#define WK_DEFAULT_NDIS_WINME 0x500
#define WK_NATIVE_NT3 "This system: WDM none, NDIS 3.0 (Windows NT 3.1)"
#define WK_WDM_STATES_NT3 "OOOAA"
#define WK_NDIS_STATES_NT3 "OOO"
#define WK_DEFAULT_WDM_NT3 0x110
#define WK_DEFAULT_NDIS_NT3 0x501
#define WK_NATIVE_NT4 "This system: WDM none, NDIS 4.0 (Windows NT 4.0/95 OSR2)"
#define WK_WDM_STATES_NT4 "OOOAA"
#define WK_NDIS_STATES_NT4 "OOO"
#define WK_DEFAULT_WDM_NT4 0x110
#define WK_DEFAULT_NDIS_NT4 0x501
#define WK_NATIVE_NT4SP3 "This system: WDM none, NDIS 4.1 (Windows NT 4.0 SP3/98)"
#define WK_WDM_STATES_NT4SP3 "OOOAA"
#define WK_NDIS_STATES_NT4SP3 "OOO"
#define WK_DEFAULT_WDM_NT4SP3 0x110
#define WK_DEFAULT_NDIS_NT4SP3 0x501
#define WK_NATIVE_WIN2000 "This system: WDM 1.10 (Windows 2000), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WIN2000 "GGOAA"
#define WK_NDIS_STATES_WIN2000 "OOG"
#define WK_DEFAULT_WDM_WIN2000 0x110
#define WK_DEFAULT_NDIS_WIN2000 0x500
#define WK_NATIVE_WINXP "This system: WDM 1.20 (Windows XP), NDIS 5.1 (Windows XP)"
#define WK_WDM_STATES_WINXP "GGGOA"
#define WK_NDIS_STATES_WINXP "GOG"
#define WK_DEFAULT_WDM_WINXP 0x120
#define WK_DEFAULT_NDIS_WINXP 0x501
#define WK_NATIVE_WIN2003 "This system: WDM 1.30 (Windows Server 2003), NDIS 5.2 (Windows Server 2003)"
#define WK_WDM_STATES_WIN2003 "GGGOA"
#define WK_NDIS_STATES_WIN2003 "GGG"
#define WK_DEFAULT_WDM_WIN2003 0x120
#define WK_DEFAULT_NDIS_WIN2003 0
#define WK_NATIVE_WINVISTA "This system: WDM 6.00 (Windows Vista), NDIS 6.0/6.1 (Windows Vista)"
#define WK_WDM_STATES_WINVISTA "GGGOA"
#define WK_NDIS_STATES_WINVISTA "GGG"
#define WK_DEFAULT_WDM_WINVISTA 0x120
#define WK_DEFAULT_NDIS_WINVISTA 0
static const WK_SETUP_LEVEL setupWdm[] = {
    {0x100, "1.00", "WDM 1.00 (Windows 98)"},
    {0x105, "1.05", "WDM 1.05 (Windows Me)"},
    {0x110, "1.10", "WDM 1.10 (Windows 2000)"},
    {0x120, "1.20", "WDM 1.20 (Windows XP)"},
    {0x600, "6.00", "WDM 6.00 (Windows 7)"},
};
static const WK_SETUP_LEVEL setupNdis[] = {
    {0x500, "5.0", "NDIS 5.0 (Windows 98 SE/Me/2000)"},
    {0x501, "5.1", "NDIS 5.1 (Windows XP)"},
    {0x614, "6.20", "NDIS 6.20 (Windows 7)"},
};
