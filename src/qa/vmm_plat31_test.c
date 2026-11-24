/* Host test of the Windows 3.x platform's own logic (src/kernel/vxd_plat31.c,
 * design record 0009, sections 3.1 and 3.4): the platform chosen by the
 * VMM's version, and SYSTEM.INI's [WINWDM] Entry lines read through stand-ins
 * of Get_Profile_String and Get_Next_Profile_String into the settings.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_plat31.h"
#include "vxd_ini31.h"

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static long outstanding;
PVOID WkPoolAllocate(SIZE_T bytes) { PVOID p = calloc(1, bytes ? bytes : 1); if (p) ++outstanding; return p; }
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }
static int logged;
VOID WkPlatDebug(PCSTR text) { (void)text; ++logged; }

/* The section as the VMM would give it: entries of one name in order. */
static const char *entries[8];
static int entryCount, firstCalls, nextCalls;
static char sectionAsked[16], keyAsked[16];
static PCSTR first(PCSTR section, PCSTR key)
{
    ++firstCalls;
    strncpy(sectionAsked, section, sizeof(sectionAsked) - 1);
    strncpy(keyAsked, key, sizeof(keyAsked) - 1);
    return entryCount ? entries[0] : NULL;
}
static PCSTR next(PCSTR previous, PCSTR key)
{
    int i;
    ++nextCalls;
    CHECK(!strcmp(key, "Entry"));
    for (i = 0; i < entryCount; ++i)
        if (entries[i] == previous) return i + 1 < entryCount ? entries[i + 1] : NULL;
    return NULL;
}
/* A section with more lines than are read: the same line for ever. */
static PCSTR endless(PCSTR previous, PCSTR key) { (void)key; ++nextCalls; return previous; }

int main(void)
{
    ULONG refused = 99, taken;
    WK_HKEY k = 0;
    char text[64];
    ULONG type, bytes;

    /* The platform by Get_VMM_Version's AH.AL (record 0009, section 3.1). */
    CHECK(WkPlat31Choose(0x0000) == WK_PLATFORM_NONE);
    CHECK(WkPlat31Choose(0x02FF) == WK_PLATFORM_NONE);
    CHECK(WkPlat31Choose(0x0300) == WK_PLATFORM_3X);   /* Windows 3.0 */
    CHECK(WkPlat31Choose(0x030A) == WK_PLATFORM_3X);   /* Windows 3.1 */
    CHECK(WkPlat31Choose(0x030B) == WK_PLATFORM_3X);
    CHECK(WkPlat31Choose(0x03FF) == WK_PLATFORM_3X);
    CHECK(WkPlat31Choose(0x0400) == WK_PLATFORM_95);   /* Windows 95 */
    CHECK(WkPlat31Choose(0x040A) == WK_PLATFORM_95);
    CHECK(WkPlat31Choose(0xABCD0300UL) == WK_PLATFORM_3X);   /* only AX counts */

    /* An empty section: nothing read, nothing refused. */
    entryCount = 0;
    CHECK(WkPlat31ReadSettings(first, next, &refused) == 0 && refused == 0);
    CHECK(!strcmp(sectionAsked, "WINWDM") && !strcmp(keyAsked, "Entry") && nextCalls == 0);

    /* Lines taken in order, a bad one refused and logged. */
    entries[0] = "Enum\\PCI\\VEN_1234&DEV_11E8\\000800\\Driver=sz:WDMQA\\0000";
    entries[1] = "not a line";
    entries[2] = "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:WKEDU.SYS";
    entryCount = 3;
    logged = 0;
    taken = WkPlat31ReadSettings(first, next, &refused);
    CHECK(taken == 2 && refused == 1 && logged > 0);
    CHECK(nextCalls == 3);
    CHECK(WkIni31RegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000", &k) == WK_ERROR_SUCCESS);
    bytes = sizeof(text);
    CHECK(WkIni31RegQueryValue(k, "NTMPDriver", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "WKEDU.SYS"));
    CHECK(WkIni31RegCloseKey(k) == WK_ERROR_SUCCESS);

    /* No more than WK_PLAT31_LINES lines are read, and that is logged. */
    entries[0] = "Enum\\Same=dword:1";
    entryCount = 1;
    nextCalls = 0; logged = 0;
    taken = WkPlat31ReadSettings(first, endless, &refused);
    CHECK(taken == WK_PLAT31_LINES && refused == 0 && nextCalls == (int)WK_PLAT31_LINES && logged == 1);

    WkIni31Reset();
    CHECK(outstanding == 0);

    if (failures) { printf("%d of %d platform checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the Windows 3.x platform: the platform chosen by the VMM's version, "
           "[WINWDM]'s Entry lines read in order into the settings, a bad line refused and logged, "
           "the number of lines read bounded.\n", checks);
    return 0;
}
