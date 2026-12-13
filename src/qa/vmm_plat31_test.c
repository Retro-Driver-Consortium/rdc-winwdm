/* Host test of the Windows 3.x platform's own logic (src/kernel/vxd_plat31.c,
 * design record 0009, sections 3.1 and 3.4): the platform chosen by the
 * VMM's version, SYSTEM.INI's [WINWDM] Entry lines read through stand-ins
 * of Get_Profile_String and Get_Next_Profile_String into the settings, and
 * the platform functions routed by the platform chosen (sections 3.2 and
 * 3.4): Get_VMM_Version called first and once, every WkPlatReg* function
 * to the VMM's registry or to the settings, scattered frames refused on
 * VMM 3.x with no page service called, the settings freed at exit.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vxd_plat31.h"
#include "vxd_ini31.h"

/* vxd_plat31.c's host-test hook: the platform not yet chosen. */
VOID WkPlat31TestReset(VOID);

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static long outstanding;
PVOID WkPoolAllocate(SIZE_T bytes) { PVOID p = calloc(1, bytes ? bytes : 1); if (p) ++outstanding; return p; }
VOID WkPoolFree(PVOID address) { if (address) { --outstanding; free(address); } }
static int logged, mismatches, privateLogged;
VOID WkPlatDebug(PCSTR text)
{
    ++logged;
    if (strstr(text, "SERIAL12345") || strstr(text, "00:11:22:33:44:55") ||
        strstr(text, "C1234567")) ++privateLogged;
    if (strstr(text, "NdisMaxLevel read-back did not match")) ++mismatches;
}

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

/* ------------------------------------------------- the routing (stage 2) */

/* Stand-ins of the VMM's thunks, each call logged by name in order. */
static char calls[64][24];
static int callCount;
static void called(const char *name)
{
    if (callCount < 64) { strncpy(calls[callCount], name, 23); calls[callCount][23] = 0; }
    ++callCount;
}
static int callsOf(const char *prefix)
{
    int i, n = 0;
    for (i = 0; i < callCount && i < 64; ++i) n += !strncmp(calls[i], prefix, strlen(prefix));
    return n;
}
static void forget(void) { callCount = 0; }

static ULONG version;
static ULONG areaAsked, areaFlags;     /* _Allocate_Global_V86_Data_Area's arguments */
ULONG WkVmmGetVersion(VOID) { called("GetVersion"); return version; }

/* The section SYSTEM.INI would give, as WkVmm31ProfileFirst and Next. */
static const char *section[4];
static int sectionCount;
/* [WINWDM] WdmApproximate=, WdmMaxLevel= and NdisMaxLevel= (records 0006, 13
 * and 0042, 3.1); NULL: not there. */
static const char *capApproxText, *capWdmText, *capNdisText;
PCSTR WkVmm31ProfileFirst(PCSTR s, PCSTR key)
{
    CHECK(!strcmp(s, "WINWDM"));
    if (!strcmp(key, "WdmApproximate")) { called("CapFirst"); return capApproxText; }
    if (!strcmp(key, "WdmMaxLevel")) { called("CapFirst"); return capWdmText; }
    if (!strcmp(key, "NdisMaxLevel")) { called("CapFirst"); return capNdisText; }
    called("ProfileFirst");
    CHECK(!strcmp(key, "Entry"));
    return sectionCount ? section[0] : NULL;
}
PCSTR WkVmm31ProfileNext(PCSTR previous, PCSTR key)
{
    int i;
    called("ProfileNext");
    CHECK(!strcmp(key, "Entry"));
    for (i = 0; i < sectionCount; ++i)
        if (section[i] == previous) return i + 1 < sectionCount ? section[i + 1] : NULL;
    return NULL;
}

/* The registry of VMM 4.x: a fixed answer per service, to tell routes apart. */
/* regMode: 0 the distinct answers above, 1 success, 2 the key is not there, 3 the key is there and
     * deleting its value fails, 4 the key is there and the value is not, 5 the key is made and setting
     * its value fails. */
static int regMode;
static BOOLEAN lockedRegistry, nativeOffered, inNative, inHosted;
BOOLEAN WkSchedInThread(VOID) { return inHosted; }
static unsigned nativeAttempts;
BOOLEAN WkFileCallNative(LONG (*routine)(PVOID), PVOID context, PLONG result)
{
    ++nativeAttempts;
    if (!nativeOffered) return FALSE;
    inNative = TRUE;
    *result = routine(context);
    inNative = FALSE;
    return TRUE;
}
static char regPath[96], regValue[32];
static ULONG regType, regData, regBytes;
static ULONG storedCap, storedIgnore, ignoreType = WK_INI31_TYPE_DWORD;
static LONG capReadError, ignoreReadError, ndis6ReadError;
static ULONG storedNdis6Disabled, ndis6Type = WK_INI31_TYPE_DWORD;
static ULONG ndis6Bytes = 4;
static BOOLEAN ignorePresent, staleReadback;
static BOOLEAN lockRefused(void) { return lockedRegistry && !inNative; }
LONG WkVmmRegOpenKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result)
{
    (void)key; called("RegOpenKey"); *result = 0x95;
    strncpy(regPath, subkey, sizeof(regPath) - 1);
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    return regMode == 1 || regMode == 3 || regMode == 4 ? 0 : regMode == 2 ? 2 : 1001;
}
LONG WkVmmRegCreateKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result)
{
    (void)key; called("RegCreateKey"); *result = 0x96;
    strncpy(regPath, subkey, sizeof(regPath) - 1);
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    return regMode == 1 || regMode == 5 ? 0 : 1002;
}
LONG WkVmmRegFlushKey(WK_HKEY key) { (void)key; called("RegFlushKey"); return lockRefused() ? WK_ERROR_LOCK_FAILED : 0; }
LONG WkVmmRegCloseKey(WK_HKEY key)
{
    (void)key; called("RegCloseKey");
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    return regMode ? 0 : 1003;
}
LONG WkVmmRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars) { (void)key; (void)index; (void)name; (void)chars; called("RegEnumKey"); return lockRefused() ? WK_ERROR_LOCK_FAILED : 1004; }
LONG WkVmmRegDeleteValue(WK_HKEY key, PCSTR name)
{
    (void)key; called("RegDeleteValue");
    strncpy(regValue, name, sizeof(regValue) - 1);
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    if (regMode == 1) {
        storedCap = 0;
        return 0;
    }
    return regMode == 4 ? 2 : 1005;
}
LONG WkVmmRegDeleteKey(WK_HKEY key, PCSTR subkey) { (void)key; (void)subkey; called("RegDeleteKey"); return lockRefused() ? WK_ERROR_LOCK_FAILED : 1006; }
LONG WkVmmRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG reserved,
    PULONG type, PVOID data, PULONG bytes)
{
    (void)key; (void)index; (void)name; (void)nameChars; (void)type; (void)data; (void)bytes;
    called("RegEnumValue"); CHECK(reserved == NULL); return lockRefused() ? WK_ERROR_LOCK_FAILED : 1007;
}
LONG WkVmmRegQueryValueEx(WK_HKEY key, PCSTR name, PULONG reserved, PULONG type, PVOID data, PULONG bytes)
{
    called("RegQueryValueEx"); CHECK(reserved == NULL);
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    if (regMode != 1 && regMode != 4) return 1008;
    CHECK((key == 0x95 || key == 0x96) && *bytes == 4);
    if (!strcmp(name, "WkNdis6Disabled")) {
        if (ndis6ReadError) return ndis6ReadError;
        *type = ndis6Type;
        *bytes = ndis6Bytes;
        *(ULONG *)data = storedNdis6Disabled;
        return WK_ERROR_SUCCESS;
    }
    if (!strcmp(name, "IgnoreLevels")) {
        if (ignoreReadError) return ignoreReadError;
        if (!ignorePresent) return WK_ERROR_FILE_NOT_FOUND;
        *type = ignoreType;
        *(ULONG *)data = storedIgnore;
    } else {
        CHECK(!strcmp(name, "NdisMaxLevel"));
        if (capReadError) return capReadError;
        if (!storedCap && !staleReadback) return WK_ERROR_FILE_NOT_FOUND;
        *type = WK_INI31_TYPE_DWORD;
        *(ULONG *)data = staleReadback ? 0x501 : storedCap;
    }
    return WK_ERROR_SUCCESS;
}
LONG WkVmmRegSetValueEx(WK_HKEY key, PCSTR name, ULONG reserved, ULONG type, const VOID *data, ULONG bytes)
{
    (void)key;
    called("RegSetValueEx"); CHECK(reserved == 0);
    strncpy(regValue, name, sizeof(regValue) - 1);
    regType = type; regBytes = bytes; regData = bytes == 4 ? *(const ULONG *)data : 0;
    if (lockRefused()) return WK_ERROR_LOCK_FAILED;
    if (regMode == 1) {
        storedCap = regData;
        return 0;
    }
    return 1009;
}

/* The pages of VMM 4.x. */
static ULONG commitFailsAt = 99;
static ULONG commitCalls;
ULONG WkVmmPageReserve(ULONG page, ULONG count, ULONG flags)
{
    called("PageReserve");
    CHECK(page == 0x80080000UL && flags == 8 && count > 0);
    return 0xC1230000UL;
}
static ULONG wpEnabled = 1, permissionResult;
static ULONG permissionPage, permissionCount, permissionFlags;
ULONG WkVmmSupervisorWriteProtect(VOID) { return wpEnabled; }
ULONG WkVmmPageModifyPermissions(ULONG page, ULONG count, ULONG andFlags, ULONG orFlags)
{
    CHECK(andFlags == 0);
    permissionPage = page;
    permissionCount = count;
    permissionFlags = orFlags;
    return permissionResult;
}
ULONG WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG physicalPage, ULONG flags)
{
    called("PageCommitPhys");
    CHECK(page == (0xC1230000UL >> 12) + commitCalls && count == 1 && flags == 0x00020000UL);
    CHECK(physicalPage == 0x100 + commitCalls);
    return commitCalls++ != commitFailsAt;
}
ULONG WkVmmPageDecommit(ULONG page, ULONG count, ULONG flags) { (void)page; (void)count; (void)flags; called("PageDecommit"); return 1; }
ULONG WkVmmPageFree(ULONG handle, ULONG flags) { (void)flags; called("PageFree"); CHECK(handle == 0xC1230000UL); return 1; }

/* Every WkPlatReg* function once, as a caller would: the results in order. */
static void everyRoute(LONG *results)
{
    WK_HKEY k = 0;
    char name[32];
    ULONG chars = sizeof(name), type = 0, bytes = 4, dword = 7;
    results[0] = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\Route", &k);
    results[1] = WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, "System\\Route", &k);
    results[2] = WkPlatRegSetValue(k, "V", WK_INI31_TYPE_DWORD, &dword, 4);
    results[3] = WkPlatRegQueryValue(k, "V", &type, &dword, &bytes);
    results[4] = WkPlatRegEnumValue(k, 0, name, &chars, &type, &dword, &bytes);
    results[5] = WkPlatRegEnumKey(WK_HKEY_LOCAL_MACHINE, 0, name, sizeof(name));
    results[6] = WkPlatRegDeleteValue(k, "V");
    results[7] = WkPlatRegCloseKey(k);
    results[8] = WkPlatRegDeleteKey(WK_HKEY_LOCAL_MACHINE, "System\\Route");
}

static void routing(void)
{
    static const char *vmm[9] = { "RegOpenKey", "RegCreateKey", "RegSetValueEx", "RegQueryValueEx",
        "RegEnumValue", "RegEnumKey", "RegDeleteValue", "RegCloseKey", "RegDeleteKey" };
    static const ULONG frames[3] = { 0x100, 0x101, 0x102 };
    LONG results[9];
    WK_HKEY k = 0;
    ULONG type, bytes, dword;
    char text[16];
    int i;

    /* Before any start nothing is chosen; the registry is the VMM's. */
    WkPlat31TestReset();
    forget();
    CHECK(WkPlatKind() == WK_PLATFORM_NONE);
    everyRoute(results);
    CHECK(callCount == 9 && callsOf("GetVersion") == 0);
    for (i = 0; i < 9; ++i) CHECK(!strcmp(calls[i], vmm[i]));

    /* A version that is neither 3.x nor 4.x: Get_VMM_Version and nothing
     * else, logged; later starts ask nothing again (record 0009, 3.1). */
    WkPlat31TestReset();
    forget(); logged = 0; version = 0x0200;
    CHECK(WkPlat31Start() == WK_PLATFORM_NONE);
    CHECK(callCount == 1 && !strcmp(calls[0], "GetVersion") && logged == 1);
    CHECK(WkPlat31Start() == WK_PLATFORM_NONE && callCount == 1);
    CHECK(WkPlatKind() == WK_PLATFORM_NONE);
    forget();
    WkPlat31Exit();
    CHECK(callCount == 0);

    /* VMM 4.x: Get_VMM_Version only, no profile service; every route to the
     * VMM's registry with its own result; frames reserved and committed. */
    WkPlat31TestReset();
    forget(); version = 0x0400;
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    CHECK(callCount == 4 && !strcmp(calls[0], "GetVersion") && callsOf("CapFirst") == 3);
    forget();
    everyRoute(results);
    CHECK(callCount == 9);
    for (i = 0; i < 9; ++i) CHECK(!strcmp(calls[i], vmm[i]));
    CHECK(results[0] == 1001 && results[1] == 1002 && results[2] == 1009 && results[3] == 1008
        && results[4] == 1007 && results[5] == 1004 && results[6] == 1005 && results[7] == 1003
        && results[8] == 1006);
    forget();
    CHECK(WkPlatRegFlushKey(123) == 0 && callsOf("RegFlushKey") == 1);
    forget(); commitCalls = 0; commitFailsAt = 99;
    CHECK(WkPlatMapFrames(frames, 3) == (PVOID)(ULONG_PTR)0xC1230000UL);
    CHECK(callCount == 4 && callsOf("PageReserve") == 1 && callsOf("PageCommitPhys") == 3);
    forget();
    CHECK(WkPlatProtectFrames((PVOID)(ULONG_PTR)0xC1230000UL, 3, FALSE));
    CHECK(permissionPage == 0xc1230UL && permissionCount == 3 && !permissionFlags);
    CHECK(WkPlatProtectFrames((PVOID)(ULONG_PTR)0xC1230000UL, 3, TRUE));
    CHECK(permissionFlags == 0x20000UL);
    wpEnabled = 0;
    CHECK(!WkPlatProtectFrames((PVOID)(ULONG_PTR)0xc1240000UL, 3, FALSE));
    CHECK(permissionPage == 0xc1230UL && permissionFlags == 0x20000UL);
    wpEnabled = 1;
    permissionResult = 0xffffffffUL;
    CHECK(!WkPlatProtectFrames((PVOID)(ULONG_PTR)0xC1230000UL, 3, TRUE));
    permissionResult = 0;
    CHECK(!WkPlatProtectFrames(NULL, 3, TRUE));
    CHECK(!WkPlatProtectFrames((PVOID)(ULONG_PTR)0xC1230000UL, 0, TRUE));
    WkPlatUnmapFrames((PVOID)(ULONG_PTR)0xC1230000UL, 3);
    CHECK(callCount == 2 && callsOf("PageDecommit") == 1 && callsOf("PageFree") == 1);
    /* A commit refused: what was committed decommitted, the range freed. */
    forget(); commitCalls = 0; commitFailsAt = 1;
    CHECK(WkPlatMapFrames(frames, 3) == NULL);
    CHECK(callsOf("PageCommitPhys") == 2 && callsOf("PageDecommit") == 1 && callsOf("PageFree") == 1);
    forget();
    CHECK(WkPlatMapFrames(frames, 0) == NULL && callCount == 0);
    /* Its parts, for the reserved mappings (design record 0040, section
     * 3.6): a range reserved, frames committed and taken out, a refused
     * commit taking out what it committed and keeping the range, the range
     * given back. */
    forget(); commitCalls = 0; commitFailsAt = 99;
    CHECK(WkPlatReserve(3) == (PVOID)(ULONG_PTR)0xC1230000UL && callCount == 1 && callsOf("PageReserve") == 1);
    CHECK(WkPlatReserve(0) == NULL && callCount == 1);
    forget();
    CHECK(WkPlatCommitFrames((PVOID)(ULONG_PTR)0xC1230000UL, frames, 2) && callCount == 2 && callsOf("PageCommitPhys") == 2);
    forget();
    WkPlatDecommit((PVOID)(ULONG_PTR)0xC1230000UL, 2);
    CHECK(callCount == 1 && callsOf("PageDecommit") == 1);
    forget(); commitCalls = 0; commitFailsAt = 1;
    CHECK(!WkPlatCommitFrames((PVOID)(ULONG_PTR)0xC1230000UL, frames, 3));
    CHECK(callsOf("PageCommitPhys") == 2 && callsOf("PageDecommit") == 1 && callsOf("PageFree") == 0);
    forget();
    WkPlatRelease((PVOID)(ULONG_PTR)0xC1230000UL);
    CHECK(callCount == 1 && callsOf("PageFree") == 1);
    commitFailsAt = 99;
    forget();
    WkPlat31Exit();
    CHECK(callCount == 0 && outstanding == 0);

    /* VMM 3.x: Get_VMM_Version first, then the section; a second start asks
     * nothing; every route to the settings and none to the VMM's registry. */
    WkPlat31TestReset();
    forget(); logged = 0; version = 0x030A;
    section[0] = "System\\Kept\\Old=sz:kept";
    section[1] = "not a line";
    sectionCount = 2;
    CHECK(WkPlat31Start() == WK_PLATFORM_3X && WkPlatKind() == WK_PLATFORM_3X);
    CHECK(callCount == 8 && !strcmp(calls[0], "GetVersion") && callsOf("CapFirst") == 3 && !strcmp(calls[4], "ProfileFirst")
        && !strcmp(calls[5], "ProfileNext") && !strcmp(calls[6], "ProfileNext") && !strcmp(calls[7], "GlobalV86"));
    CHECK(areaAsked == WK_DOS31_AREA && areaFlags == (WK_GVDA_PARA_ALIGN | WK_GVDA_ZERO_INIT));
    CHECK(logged >= 2);   /* the refused line, the platform */
    forget();
    CHECK(WkPlat31Start() == WK_PLATFORM_3X && callCount == 0);
    everyRoute(results);
    CHECK(callCount == 0);
    /* The settings' own answers: the key not there until it is created. */
    CHECK(results[0] == WK_ERROR_FILE_NOT_FOUND);
    for (i = 1; i < 9; ++i) CHECK(results[i] == WK_ERROR_SUCCESS);
    /* What the settings hold after the routes: the line read, the key made
     * through the routes deleted again. */
    CHECK(WkIni31RegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\Route", &k) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\Kept", &k) == WK_ERROR_SUCCESS);
    bytes = sizeof(text);
    CHECK(WkPlatRegQueryValue(k, "Old", &type, text, &bytes) == WK_ERROR_SUCCESS && !strcmp(text, "kept"));
    bytes = sizeof(dword);
    CHECK(WkPlatRegQueryValue(k, "Missing", &type, &dword, &bytes) == WK_ERROR_FILE_NOT_FOUND);
    CHECK(WkPlatRegCloseKey(k) == WK_ERROR_SUCCESS);
    CHECK(callCount == 0);

    CHECK(WkPlatRegFlushKey(k) != WK_ERROR_SUCCESS && callCount == 0);

    /* Scattered frames refused, with no page service called (question 71). */
    forget();
    CHECK(WkPlatMapFrames(frames, 3) == NULL && callCount == 0);
    WkPlatUnmapFrames(NULL, 3);
    CHECK(WkPlatReserve(3) == NULL && callCount == 0);
    CHECK(callCount == 0);

    /* System_Exit: the settings freed, the platform kept, no service called. */
    CHECK(outstanding > 0);
    WkPlat31Exit();
    CHECK(outstanding == 0 && callCount == 0 && WkPlatKind() == WK_PLATFORM_3X);
    CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\Kept", &k) == WK_ERROR_FILE_NOT_FOUND && callCount == 0);
}

/* ------------------------------------ the maximum reported level */

/* Design record 0006, section 13: [WINWDM] WdmMaxLevel= and NdisMaxLevel=,
 * read at Device_Init on both platforms; a value that is no level, or above
 * what is implemented, ignored and logged; the NDIS value given to WKNDIS.SYS
 * where it reads it. */
static void caps(void)
{
    WK_HKEY k = 0;
    ULONG type, bytes, dword;
    unsigned platform;
    static const ULONG versions[2] = { 0x0400, 0x030A };
    for (platform = 0; platform < 2; ++platform) {
        ULONG kind = platform ? WK_PLATFORM_3X : WK_PLATFORM_95;
        version = versions[platform];
        sectionCount = 0;
        /* No setting: what is implemented, nothing logged for it, nothing set. */
        WkPlat31TestReset(); forget(); logged = 0; capApproxText = capWdmText = capNdisText = NULL;
        CHECK(WkPlat31Start() == kind);
        CHECK(WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && WkPlat31NdisCap() == 0);
        CHECK(callsOf("CapFirst") == 3);
        WkPlat31Exit();
        /* WDM: 1.0 is the level reported here, so it lowers nothing and says nothing. */
        WkPlat31TestReset(); logged = 0; capWdmText = "1.0"; capNdisText = NULL;
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && logged == (platform ? 1 : 0) + 0);
        WkPlat31Exit();
        /* Above what is implemented (1.10, 1.20, the registry's numbers): ignored and logged. */
        WkPlat31TestReset(); forget(); logged = 0; capWdmText = "1.10";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && logged >= 1);
        WkPlat31Exit();
        WkPlat31TestReset(); logged = 0; capWdmText = "0x120";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && logged >= 1);
        WkPlat31Exit();
        /* Not a level: ignored and logged. */
        WkPlat31TestReset(); logged = 0; capWdmText = "C1234567";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && logged >= 1);
        WkPlat31Exit();
        WkPlat31TestReset(); logged = 0; capWdmText = "";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && logged >= 1);
        WkPlat31Exit();
        /* NDIS: 5.0 and 5.1 are taken (WKNDIS.SYS judges them against what it implements); the rest ignored, logged. */
        WkPlat31TestReset(); logged = 0; capWdmText = NULL; capNdisText = "5.0";
        CHECK(WkPlat31Start() == kind && WkPlat31NdisCap() == 0x500);
        WkPlat31Exit();
        WkPlat31TestReset(); capNdisText = "5.1";
        CHECK(WkPlat31Start() == kind && WkPlat31NdisCap() == 0x501);
        WkPlat31Exit();
        WkPlat31TestReset(); capNdisText = " 0x500 ";
        CHECK(WkPlat31Start() == kind && WkPlat31NdisCap() == 0x500);
        WkPlat31Exit();
        WkPlat31TestReset(); logged = 0; capNdisText = "00:11:22:33:44:55";
        CHECK(WkPlat31Start() == kind && WkPlat31NdisCap() == 0 && logged >= 1);
        WkPlat31Exit();
        WkPlat31TestReset(); logged = 0; capNdisText = "1.10";
        CHECK(WkPlat31Start() == kind && WkPlat31NdisCap() == 0 && logged >= 1);
        WkPlat31Exit();
        /* The two are separate: a WDM value does not reach NDIS and the other way. */
        WkPlat31TestReset(); capWdmText = "1.0"; capNdisText = "5.1";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && WkPlat31NdisCap() == 0x501);
        WkPlat31Exit();
        WkPlat31TestReset(); capWdmText = "5.0"; capNdisText = "1.0";
        CHECK(WkPlat31Start() == kind && WkPlat31WdmLevel() == 0x100 && WkPlat31NdisCap() == 0);
        WkPlat31Exit();
    }

    /* Windows 95 gives the NDIS value through the VMM's registry, once. */
    version = 0x0400; regMode = 1; capWdmText = NULL; capNdisText = "5.1";
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 6 && !strcmp(calls[0], "RegCreateKey") && !strcmp(calls[1], "RegSetValueEx") &&
          callsOf("RegQueryValueEx") == 3 && !strcmp(calls[5], "RegCloseKey"));
    CHECK(!strcmp(regPath, "System\\CurrentControlSet\\Services\\WinWdm") && !strcmp(regValue, "NdisMaxLevel"));
    CHECK(regType == 4 && regBytes == 4 && regData == 0x501);
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 0);
    WkPlat31Exit();
    /* Not set: a value an earlier start left is taken away, and no key is made. */
    capNdisText = NULL; regMode = 1;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 6 && !strcmp(calls[0], "RegOpenKey") && !strcmp(calls[1], "RegDeleteValue") &&
          callsOf("RegQueryValueEx") == 3 && !strcmp(calls[5], "RegCloseKey"));
    CHECK(!strcmp(regValue, "NdisMaxLevel") && callsOf("RegCreateKey") == 0);
    WkPlat31Exit();
    /* Not set and no key: nothing made, nothing deleted. */
    regMode = 2;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 1 && !strcmp(calls[0], "RegOpenKey"));
    WkPlat31Exit();
    /* An unexpected VMM open result is preserved and logged by status. */
    regMode = 0;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "Enum\\USB\\SERIAL12345", &k) == 1001);
    CHECK(callsOf("RegOpenKey") == 1 && logged == 3 && !privateLogged);

    /* Retail's hosted call refuses the lock. The same path and an owned
     * key handle work on a native VMM thread. A missing key stays missing. */
    lockedRegistry = TRUE;
    nativeOffered = TRUE;
    inHosted = TRUE;
    nativeAttempts = 0;
    regMode = 1;
    {
        ULONG type = 0, bytes = 4, value = 0, chars = 8;
        char name[8];
        storedCap = 0x500;
        CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &k) == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegQueryValue(k, "NdisMaxLevel", &type, &value, &bytes) == WK_ERROR_SUCCESS);
        CHECK(type == WK_INI31_TYPE_DWORD && bytes == 4 && value == 0x500);
        CHECK(WkPlatRegCloseKey(k) == WK_ERROR_SUCCESS && nativeAttempts == 3);
        regMode = 2;
        CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &k) == WK_ERROR_FILE_NOT_FOUND);
        CHECK(nativeAttempts == 4);
        nativeOffered = FALSE;
        CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &k) == WK_ERROR_LOCK_FAILED);
        CHECK(nativeAttempts == 5);
        CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &k) == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegSetValue(k, "NdisMaxLevel", WK_INI31_TYPE_DWORD, &value, 4) == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegDeleteValue(k, "NdisMaxLevel") == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegDeleteKey(k, "Child") == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegEnumKey(k, 0, name, sizeof(name)) == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegEnumValue(k, 0, name, &chars, &type, &value, &bytes) == WK_ERROR_LOCK_FAILED);
        CHECK(WkPlatRegFlushKey(k) == WK_ERROR_LOCK_FAILED && nativeAttempts == 12);
        nativeOffered = TRUE;
        regMode = 1;
        CHECK(WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &k) == WK_ERROR_SUCCESS && k == 0x96);
        CHECK(WkPlatRegSetValue(k, "NdisMaxLevel", WK_INI31_TYPE_DWORD, &value, 4) == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegDeleteValue(k, "NdisMaxLevel") == WK_ERROR_SUCCESS);
        CHECK(WkPlatRegDeleteKey(k, "Child") == 1006);
        CHECK(WkPlatRegEnumKey(k, 0, name, sizeof(name)) == 1004);
        CHECK(WkPlatRegEnumValue(k, 0, name, &chars, &type, &value, &bytes) == 1007);
        CHECK(WkPlatRegFlushKey(k) == WK_ERROR_SUCCESS && nativeAttempts == 19);
    }
    lockedRegistry = inHosted = FALSE;
    regMode = 0;
    WkPlat31Exit();
    /* The registry refuses the key: logged, the level setting stays as read, and it is asked again
     * (the next devnode, Init_Complete) until it is given. */
    regMode = 0; capNdisText = "5.0";
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 1 && callsOf("RegSetValueEx") == 0 && logged == 1 && WkPlat31NdisCap() == 0x500);
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 2 && logged == 2);
    regMode = 1;
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 3 && callsOf("RegSetValueEx") == 1 && logged == 3);
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 3);
    WkPlat31Exit();
    /* The value is refused, the key made and closed: logged, asked again, and given once it is taken. */
    regMode = 5; capNdisText = "5.0";
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 1 && callsOf("RegSetValueEx") == 1 && callsOf("RegCloseKey") == 1 && logged == 1);
    WkPlat31PublishCaps();
    CHECK(callsOf("RegSetValueEx") == 2 && callsOf("RegCloseKey") == 2 && logged == 2);
    regMode = 1;
    WkPlat31PublishCaps();
    CHECK(callsOf("RegSetValueEx") == 3 && logged == 3);
    WkPlat31PublishCaps();
    CHECK(callsOf("RegSetValueEx") == 3);
    WkPlat31Exit();
    /* Neither the key nor the value is taken: logged, asked again. */
    regMode = 0;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    WkPlat31PublishCaps();
    WkPlat31PublishCaps();
    CHECK(callsOf("RegCreateKey") == 2 && logged == 2);
    WkPlat31Exit();
    /* Not set, and the stale value cannot be taken away: logged, asked again; where it is already
     * not there, that is as good as taking it away and nothing is logged. */
    capNdisText = NULL; regMode = 3;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    WkPlat31PublishCaps();
    CHECK(callsOf("RegDeleteValue") == 1 && logged == 1);
    WkPlat31PublishCaps();
    CHECK(callsOf("RegDeleteValue") == 2 && logged == 2);
    WkPlat31Exit();
    regMode = 4;
    storedCap = 0;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_95);
    forget(); logged = 0;
    WkPlat31PublishCaps();
    WkPlat31PublishCaps();
    CHECK(callsOf("RegDeleteValue") == 1 && logged == 0);
    WkPlat31Exit();
    regMode = 0;
    /* Before any platform is chosen: nothing. */
    WkPlat31TestReset();
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 0);

    /* Retail: the native control path can read the key before the hosted
     * loader runs. A registry failure keeps the parsed cap and does not enable the override. */
    {
        ULONG cap, ignore;
        unsigned i;
        version = 0x0400;
        capNdisText = "5.0";
        regMode = 1;
        ignorePresent = TRUE;
        storedIgnore = 1;
        WkPlat31TestReset();
        CHECK(WkPlat31Start() == WK_PLATFORM_95);
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0);
        mismatches = 0;
        staleReadback = TRUE;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0 && storedCap == 0x500 && mismatches == 1);
        staleReadback = FALSE;
        capReadError = WK_ERROR_LOCK_FAILED;
        nativeAttempts = 0;
        nativeOffered = FALSE;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0);
        CHECK(mismatches == 2 && nativeAttempts == 0);
        capReadError = 0;
        ignoreReadError = WK_ERROR_GEN_FAILURE;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0);
        ignoreReadError = 0;
        regMode = 0;                 /* host key cannot be created */
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0);
        regMode = 5;
        storedCap = 0x501;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0 && storedCap == 0x501);
        regMode = 1;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 1);
        storedIgnore = 0;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 1);
        WkPlat31Exit();

        capNdisText = NULL;
        regMode = 3;                 /* stale value survives the failed delete */
        WkPlat31TestReset();
        CHECK(WkPlat31Start() == WK_PLATFORM_95);
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0 && ignore == 0 && storedCap == 0x500);
        regMode = 1;
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0 && ignore == 0 && storedCap == 0);
        WkPlat31Exit();

        capNdisText = "5.0";
        ignoreType = 1;
        storedIgnore = 1;
        WkPlat31TestReset();
        CHECK(WkPlat31Start() == WK_PLATFORM_95);
        WkPlat31PublishCaps();
        WkPlat95BootNdisLevels(&cap, &ignore);
        CHECK(cap == 0x500 && ignore == 0);
        WkPlat31Exit();
        ignorePresent = FALSE;

        /* The native boot path can read the flag before a worker exists. */
        capReadError = WK_ERROR_LOCK_FAILED;
        storedNdis6Disabled = 1;
        WkPlat31TestReset();
        CHECK(WkPlat31Start() == WK_PLATFORM_95 && !WkPlat95BootNdis6Disabled());
        WkPlat31PublishCaps();
        CHECK(WkPlat95BootNdis6Disabled());
        WkPlat31Exit();
        capReadError = 0;

        for (i = 0; i < 4; ++i) {
            ndis6Type = i == 0 ? 1 : WK_INI31_TYPE_DWORD;
            ndis6Bytes = i == 1 ? 2 : 4;
            storedNdis6Disabled = i == 2 ? 2 : 1;
            ndis6ReadError = i == 3 ? WK_ERROR_FILE_NOT_FOUND : 0;
            WkPlat31TestReset();
            CHECK(WkPlat31Start() == WK_PLATFORM_95);
            WkPlat31PublishCaps();
            CHECK(!WkPlat95BootNdis6Disabled());
            WkPlat31Exit();
        }
    }

    /* Windows 3.x: into the settings, where WKNDIS.SYS's registry reads find it; the VMM's registry is not touched. */
    version = 0x030A; regMode = 0; capNdisText = "5.0"; sectionCount = 0;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_3X);
    forget();
    WkPlat31PublishCaps();
    CHECK(callCount == 0);
    CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\WinWdm", &k) == WK_ERROR_SUCCESS);
    bytes = sizeof(dword);
    CHECK(WkPlatRegQueryValue(k, "NdisMaxLevel", &type, &dword, &bytes) == WK_ERROR_SUCCESS && type == 4 && dword == 0x500);
    CHECK(WkPlatRegCloseKey(k) == WK_ERROR_SUCCESS);
    WkPlat31Exit();
    /* Unset on 3.x: no key made. */
    capNdisText = NULL;
    WkPlat31TestReset();
    CHECK(WkPlat31Start() == WK_PLATFORM_3X);
    WkPlat31PublishCaps();
    CHECK(WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, "System\\CurrentControlSet\\Services\\WinWdm", &k) == WK_ERROR_FILE_NOT_FOUND);
    WkPlat31Exit();
    capWdmText = capNdisText = NULL;
    CHECK(outstanding == 0);
}

/* ------------------------------------ the WDM 1.20 opt-in (record 0042) */

/* [WINWDM] WdmApproximate selects the default, 1.20 or 6.00 on Windows
 * 95. Unknown values and options on Windows 3.x are logged. WdmMaxLevel
 * lowers the selected level when a lower ceiling is supplied. */
static void optIn(void)
{
    static const WK_EXPORT table[2] = { { "ExSystemTimeToLocalTime", (PVOID)1 }, { NULL, NULL } };
    static const ULONG versions[2] = { 0x0400, 0x030A };
    static const char *const ceilings[] = { NULL, "6.00", "1.20", "1.10", "1.05", "1.0" };
    static const ULONG limited[] = { 0x600, 0x600, 0x120, 0x110, 0x105, 0x100 };
    unsigned platform;

    CHECK(WkPlat31WdmImplemented(FALSE) == WK_WDM_IMPLEMENTED);
    CHECK(WkPlat31WdmImplemented(WK_WDM_IMPLEMENTED_OPTED) == WK_WDM_IMPLEMENTED_OPTED);
    CHECK(WkPlat31WdmImplemented(WK_WDM_IMPLEMENTED_600) == WK_WDM_IMPLEMENTED_600);
    CHECK(WkPlat31WdmImplemented(3) == WK_WDM_IMPLEMENTED);
    CHECK(WkPlat31ApproximateTable(TRUE, table) == table);
    CHECK(WkPlat31ApproximateTable(FALSE, table) == NULL);

    for (platform = 0; platform < 2; ++platform) {
        ULONG kind = platform ? WK_PLATFORM_3X : WK_PLATFORM_95;
        version = versions[platform];
        sectionCount = 0;
        capWdmText = capNdisText = NULL;
        /* No entry: the default, not opted in, no line for the setting. */
        WkPlat31TestReset(); forget(); logged = 0; capApproxText = NULL;
        CHECK(WkPlat31Start() == kind);
        CHECK(!WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED);
        CHECK(callsOf("CapFirst") == 3 && logged == (platform ? 1 : 0));
        WkPlat31Exit();
        /* '0': the default. */
        WkPlat31TestReset(); logged = 0; capApproxText = "0";
        CHECK(WkPlat31Start() == kind && !WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED);
        CHECK(logged == (platform ? 1 : 0));
        WkPlat31Exit();
        /* '1': opts in on Windows 95, ignored on Windows 3.x. */
        WkPlat31TestReset(); logged = 0; capApproxText = "1";
        CHECK(WkPlat31Start() == kind);
        if (kind == WK_PLATFORM_95) {
            CHECK(WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_OPTED && logged == 0);
        } else {
            CHECK(!WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && logged >= 2);
        }
        WkPlat31Exit();
        WkPlat31TestReset(); logged = 0; capApproxText = "2";
        CHECK(WkPlat31Start() == kind);
        if (kind == WK_PLATFORM_95) {
            CHECK(WkPlat31WdmOptedIn() == 0x600 && WkPlat31WdmLevel() == 0x600 && logged == 0);
        } else {
            CHECK(!WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == 0x100 && logged >= 2);
        }
        WkPlat31Exit();
        /* Other text: 0, logged. */
        WkPlat31TestReset(); logged = 0; capApproxText = "SERIAL12345";
        CHECK(WkPlat31Start() == kind && !WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED);
        CHECK(logged >= (platform ? 2 : 1));
        WkPlat31Exit();
    }

    /* '2' on every Windows 95 VMM (4.00 to 4.09: OSR2.1's reports above
     * 4.00) and not on Windows 98's 4.10 (record 0094). */
    {
        static const ULONG vmm95[] = { 0x0400, 0x0401, 0x0403, 0x0409 };
        unsigned i;
        capWdmText = capNdisText = NULL;
        for (i = 0; i < sizeof(vmm95) / sizeof(vmm95[0]); ++i) {
            version = vmm95[i];
            WkPlat31TestReset(); logged = 0; capApproxText = "2";
            CHECK(WkPlat31Start() == WK_PLATFORM_95);
            CHECK(WkPlat31WdmOptedIn() == 0x600 && WkPlat31WdmLevel() == 0x600 && logged == 0);
            WkPlat31Exit();
        }
        version = 0x040A;
        WkPlat31TestReset(); logged = 0; capApproxText = "2";
        CHECK(WkPlat31Start() == WK_PLATFORM_95);
        CHECK(!WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && logged >= 1);
        WkPlat31Exit();
    }

    /* WdmMaxLevel with and without the option, on Windows 95. */
    version = 0x0400; capApproxText = capWdmText = capNdisText = NULL;
    /* Without the option: 1.20 and 1.10 are above what is implemented. */
    WkPlat31TestReset(); logged = 0; capWdmText = "1.20";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && !WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && logged >= 1);
    WkPlat31Exit();
    WkPlat31TestReset(); logged = 0; capWdmText = "1.10";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && logged >= 1);
    WkPlat31Exit();
    WkPlat31TestReset(); logged = 0; capWdmText = "1.0";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED && logged == 0);
    WkPlat31Exit();
    /* With the option: 1.20 in force, 1.10 and 1.0 lower it. */
    WkPlat31TestReset(); logged = 0; capApproxText = "1"; capWdmText = "1.20";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == WK_WDM_IMPLEMENTED_OPTED && logged == 0);
    WkPlat31Exit();
    WkPlat31TestReset(); logged = 0; capApproxText = "1"; capWdmText = "1.10";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmLevel() == 0x110 && logged >= 1);
    WkPlat31Exit();
    WkPlat31TestReset(); logged = 0; capApproxText = "1"; capWdmText = "1.0";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmLevel() == 0x100 && logged >= 1);
    WkPlat31Exit();
    for (platform = 0; platform < sizeof(ceilings) / sizeof(ceilings[0]); ++platform) {
        WkPlat31TestReset(); logged = 0; capApproxText = "2"; capWdmText = ceilings[platform];
        CHECK(WkPlat31Start() == WK_PLATFORM_95);
        CHECK(WkPlat31WdmOptedIn() == 0x600 && WkPlat31WdmLevel() == limited[platform]);
        CHECK(platform < 2 ? logged == 0 : logged > 0);
        WkPlat31Exit();
    }
    WkPlat31TestReset(); logged = 0; capApproxText = "1"; capWdmText = "6.00";
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && WkPlat31WdmLevel() == 0x120 && logged > 0);
    WkPlat31Exit();
    WkPlat31TestReset(); logged = 0; capApproxText = "2"; capWdmText = NULL; version = 0x040a;
    CHECK(WkPlat31Start() == WK_PLATFORM_95 && !WkPlat31WdmOptedIn() && WkPlat31WdmLevel() == 0x100);
    CHECK(logged > 0);
    WkPlat31Exit();
    capApproxText = capWdmText = capNdisText = NULL;
    CHECK(outstanding == 0);
}

/* ------------------------------------------- the image reads (3.5) */

/* MS-DOS as int 21h answers in the System VM: one file, the V86 area the
 * stand-in of _Allocate_Global_V86_Data_Area gave. */
static _Alignas(16) UCHAR area[WK_DOS31_AREA];
static ULONG giveArea = 1;
ULONG_PTR WkVmm31GlobalV86(ULONG bytes, ULONG flags)
{
    called("GlobalV86");
    areaAsked = bytes; areaFlags = flags;
    return giveArea ? (ULONG_PTR)area : 0;
}
static UCHAR fileData[5000];
static ULONG fileSize = 5000, filePos, shortReadAt = 0xFFFFFFFFUL, maxRead, dosCalls, closes, opens;
static int fileOpen, failOpen, failSeek;
static char opened[WK_DOS31_PATH];
ULONG WkDos31Int21(WK_DOS31 *r)
{
    ULONG fn = (r->Eax >> 8) & 0xFF, handle = 7;
    ++dosCalls;
    /* DS is the area's paragraph (only the low 20 bits of a linear address
     * reach it); the offsets are DX. */
    CHECK(r->Ds == (((ULONG)(ULONG_PTR)area >> 4) & 0xFFFF));
    switch (fn) {
    case 0x3D:
        CHECK((r->Eax & 0xFF) == 0 && r->Edx == WK_DOS31_BLOCK);   /* read only, the path after the block */
        strncpy(opened, (const char *)area + r->Edx, sizeof(opened) - 1);
        ++opens;
        if (failOpen) { r->Eax = 2; return 1; }
        fileOpen = 1; filePos = 0;
        r->Eax = handle;
        return 0;
    case 0x42:
        CHECK(fileOpen && r->Ebx == handle && r->Ecx == 0 && r->Edx == 0);
        if (failSeek) { r->Eax = 6; return 1; }
        filePos = (r->Eax & 0xFF) == 2 ? fileSize : 0;
        r->Eax = filePos & 0xFFFF; r->Edx = filePos >> 16;
        return 0;
    case 0x3F: {
        ULONG n = r->Ecx;
        CHECK(fileOpen && r->Ebx == handle && r->Edx == 0 && n <= WK_DOS31_BLOCK);
        if (n > maxRead) maxRead = n;
        if (filePos >= shortReadAt) n = 0;
        if (n > fileSize - filePos) n = fileSize - filePos;
        memcpy(area, fileData + filePos, n);
        filePos += n;
        r->Eax = n;
        return 0;
    }
    case 0x3E:
        CHECK(fileOpen && r->Ebx == handle);
        fileOpen = 0; ++closes;
        return 0;
    }
    CHECK(!"an int 21h function the reads do not use");
    return 1;
}

static void reads(void)
{
    PUCHAR bytes = (PUCHAR)1;
    ULONG size = 1, i;
    char longPath[300];
    for (i = 0; i < sizeof(fileData); ++i) fileData[i] = (UCHAR)(i * 7);

    /* Not on VMM 3.x: nothing called, nothing read. */
    WkPlat31TestReset();
    version = 0x0400; forget();
    WkPlat31Start();
    CHECK(callsOf("GlobalV86") == 0);
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", &bytes, &size) && !bytes && !size && dosCalls == 0);

    /* VMM 3.x: the whole file through blocks of the area, closed. */
    WkPlat31TestReset();
    version = 0x030A; sectionCount = 0; forget();
    WkPlat31Start();
    CHECK(callsOf("GlobalV86") == 1);
    CHECK(WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", &bytes, &size));
    CHECK(size == 5000 && bytes && !memcmp(bytes, fileData, 5000));
    CHECK(!strcmp(opened, "C:\\WINDOWS\\SYSTEM\\WKEDU.SYS") && closes == 1 && !fileOpen && maxRead == WK_DOS31_BLOCK);
    CHECK(dosCalls == 1 + 2 + 3 + 1);   /* open, two seeks, three reads, close */
    WkPoolFree(bytes);

    /* An open refused: FALSE, nothing to close. */
    failOpen = 1; closes = 0;
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\GONE.SYS", &bytes, &size) && !bytes && closes == 0);
    failOpen = 0;
    /* A seek refused, a read that stops short, an empty file: closed, nothing kept. */
    failSeek = 1;
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", &bytes, &size) && !bytes && closes == 1 && !fileOpen);
    failSeek = 0;
    shortReadAt = 4096;
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", &bytes, &size) && !bytes && closes == 2 && !fileOpen);
    shortReadAt = 0xFFFFFFFFUL;
    fileSize = 0;
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\EMPTY.SYS", &bytes, &size) && !bytes && closes == 3);
    fileSize = 5000;
    /* A path longer than the area holds: refused before MS-DOS is called. */
    memset(longPath, 'A', sizeof(longPath) - 1); longPath[sizeof(longPath) - 1] = 0;
    i = dosCalls;
    CHECK(!WkPlat31ReadFile(longPath, &bytes, &size) && dosCalls == i);
    /* No area at Device_Init: nothing read. */
    WkPlat31TestReset();
    giveArea = 0; forget(); logged = 0;
    WkPlat31Start();
    CHECK(callsOf("GlobalV86") == 1 && logged >= 2);
    i = dosCalls;
    CHECK(!WkPlat31ReadFile("C:\\WINDOWS\\SYSTEM\\WKEDU.SYS", &bytes, &size) && dosCalls == i);
    giveArea = 1;
    WkPlat31Exit();
    CHECK(outstanding == 0);
}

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
    entries[1] = "SERIAL12345";
    entries[2] = "System\\CurrentControlSet\\Services\\Class\\WDMQA\\0000\\NTMPDriver=sz:WKEDU.SYS";
    entryCount = 3;
    logged = 0;
    taken = WkPlat31ReadSettings(first, next, &refused);
    CHECK(taken == 2 && refused == 1 && logged == 1 && !privateLogged);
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

    routing();
    caps();
    optIn();
    reads();

    CHECK(!privateLogged);
    if (failures) { printf("%d of %d platform checks failed\n", failures, checks); return 1; }
    printf("PASS: %d checks of the Windows 3.x platform: the platform chosen by the VMM's version, "
           "[WINWDM]'s Entry lines read in order into the settings, a bad line refused and logged, "
           "the number of lines read bounded, Get_VMM_Version first and once, every registry function "
           "routed by the platform, scattered frames refused on VMM 3.x, the settings freed at exit, the maximum reported level of both kinds read on both platforms and given to WKNDIS.SYS, the WDM opt-ins read on both platforms and WdmMaxLevel held to them, the V86 area reserved at Device_Init and whole files read through MS-DOS, each failure closing the file and keeping nothing.\n", checks);
    return 0;
}
