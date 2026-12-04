/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Generated from levels.json by gen_levels.py.
 */
#define WK_NATIVE_WIN95 "This system: WDM none, NDIS 3.1 (Windows for Workgroups 3.11/95)"
#define WK_WDM_STATES_WIN95 "OAAA"
#define WK_NDIS_STATES_WIN95 "OO"
#define WK_DEFAULT_WDM_WIN95 0x100
#define WK_DEFAULT_NDIS_WIN95 0x501
#define WK_NATIVE_WIN95R2 "This system: WDM none, NDIS 4.0 (Windows NT 4.0/95 OSR2)"
#define WK_WDM_STATES_WIN95R2 "OAAA"
#define WK_NDIS_STATES_WIN95R2 "OO"
#define WK_DEFAULT_WDM_WIN95R2 0x100
#define WK_DEFAULT_NDIS_WIN95R2 0x501
#define WK_NATIVE_WIN98 "This system: WDM 1.00 (Windows 98), NDIS 4.1 (Windows NT 4.0 SP3/98)"
#define WK_WDM_STATES_WIN98 "OGGA"
#define WK_NDIS_STATES_WIN98 "OG"
#define WK_DEFAULT_WDM_WIN98 0x100
#define WK_DEFAULT_NDIS_WIN98 0
#define WK_NATIVE_WIN98SE "This system: WDM 1.00 (Windows 98), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WIN98SE "OGGA"
#define WK_NDIS_STATES_WIN98SE "OG"
#define WK_DEFAULT_WDM_WIN98SE 0x100
#define WK_DEFAULT_NDIS_WIN98SE 0x500
#define WK_NATIVE_WINME "This system: WDM 1.05 (Windows Me), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WINME "GOGA"
#define WK_NDIS_STATES_WINME "OG"
#define WK_DEFAULT_WDM_WINME 0x105
#define WK_DEFAULT_NDIS_WINME 0x500
#define WK_NATIVE_NT3 "This system: WDM none, NDIS 3.0 (Windows NT 3.1)"
#define WK_WDM_STATES_NT3 "OOOA"
#define WK_NDIS_STATES_NT3 "OO"
#define WK_DEFAULT_WDM_NT3 0x110
#define WK_DEFAULT_NDIS_NT3 0x501
#define WK_NATIVE_NT4 "This system: WDM none, NDIS 4.0 (Windows NT 4.0/95 OSR2)"
#define WK_WDM_STATES_NT4 "OOOA"
#define WK_NDIS_STATES_NT4 "OO"
#define WK_DEFAULT_WDM_NT4 0x110
#define WK_DEFAULT_NDIS_NT4 0x501
#define WK_NATIVE_NT4SP3 "This system: WDM none, NDIS 4.1 (Windows NT 4.0 SP3/98)"
#define WK_WDM_STATES_NT4SP3 "OOOA"
#define WK_NDIS_STATES_NT4SP3 "OO"
#define WK_DEFAULT_WDM_NT4SP3 0x110
#define WK_DEFAULT_NDIS_NT4SP3 0x501
#define WK_NATIVE_WIN2000 "This system: WDM 1.10 (Windows 2000), NDIS 5.0 (Windows 98 SE/Me/2000)"
#define WK_WDM_STATES_WIN2000 "GGOA"
#define WK_NDIS_STATES_WIN2000 "OG"
#define WK_DEFAULT_WDM_WIN2000 0x110
#define WK_DEFAULT_NDIS_WIN2000 0x500
static const WK_SETUP_LEVEL setupWdm[] = {
    {0x100, "1.00", "WDM 1.00 (Windows 98)"},
    {0x105, "1.05", "WDM 1.05 (Windows Me)"},
    {0x110, "1.10", "WDM 1.10 (Windows 2000)"},
    {0x120, "1.20", "WDM 1.20 (Windows XP)"},
};
static const WK_SETUP_LEVEL setupNdis[] = {
    {0x500, "5.0", "NDIS 5.0 (Windows 98 SE/Me/2000)"},
    {0x501, "5.1", "NDIS 5.1 (Windows XP)"},
};
