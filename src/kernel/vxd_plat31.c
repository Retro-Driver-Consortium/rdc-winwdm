/*
 * The Windows 3.x platform's own logic (design record 0009, sections 3.1,
 * 3.2 and 3.4): the platform chosen by the VMM's version, the settings read
 * from SYSTEM.INI, and the platform functions routed by it (the registry to
 * the settings, scattered frames refused on VMM 3.x). The calls into the VMM
 * are the thunks of vxd_plat.asm and vxd_plat31.asm, declared here as
 * vxd_plat.c declares them, so that the host test supplies them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"
#include "vxd_ini31.h"
#include "../include/wkvercap.h"

/* Values from the Windows 98 SE DDK's VMM.H. */
#define PR_SYSTEM 0x80080000UL
#define PR_FIXED 0x00000008UL
#define PC_WRITEABLE 0x00020000UL

ULONG WK_CDECL WkVmmGetVersion(VOID);
ULONG WK_CDECL WkVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkVmmPageReserve(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmPageDecommit(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG physicalPage, ULONG flags);
LONG WK_CDECL WkVmmRegOpenKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WK_CDECL WkVmmRegCreateKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WK_CDECL WkVmmRegCloseKey(WK_HKEY key);
LONG WK_CDECL WkVmmRegFlushKey(WK_HKEY key);
LONG WK_CDECL WkVmmRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars);
LONG WK_CDECL WkVmmRegDeleteValue(WK_HKEY key, PCSTR name);
LONG WK_CDECL WkVmmRegDeleteKey(WK_HKEY key, PCSTR subkey);
LONG WK_CDECL WkVmmRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG reserved,
    PULONG type, PVOID data, PULONG bytes);
LONG WK_CDECL WkVmmRegQueryValueEx(WK_HKEY key, PCSTR name, PULONG reserved, PULONG type, PVOID data, PULONG bytes);
LONG WK_CDECL WkVmmRegSetValueEx(WK_HKEY key, PCSTR name, ULONG reserved, ULONG type, const VOID *data, ULONG bytes);

/* The platform, chosen once at stage 2's start (record 0009, section 3.1). */
static ULONG platformKind = WK_PLATFORM_NONE;
static ULONG vmmVersion;                /* Get_VMM_Version's AH.AL, 0 before it is asked */
static BOOLEAN platformAsked;
ULONG WkPlatKind(VOID) { return platformKind; }
ULONG WkPlat31VmmVersion(VOID) { return vmmVersion; }
static BOOLEAN win3x(VOID) { return platformKind == WK_PLATFORM_3X; }

/* The V86 area of the image reads, reserved at Device_Init on VMM 3.x. */
static ULONG_PTR dosArea;

/* Get_VMM_Version gives AH.AL: 3.00 to 3.FF is VMM 3.x (Windows 3.0, 3.1 and
 * Windows for Workgroups 3.11), 4.00 and above Windows 95's. Anything else
 * is none, and stage 2 is not started. */
ULONG WkPlat31Choose(ULONG version)
{
    version &= 0xFFFF;
    if (version >= 0x0400) return WK_PLATFORM_95;
    if (version >= 0x0300) return WK_PLATFORM_3X;
    return WK_PLATFORM_NONE;
}

/* Get_Next_Profile_String finds the next entry with a name already known
 * (record 0009, section 3.4), so every line of the section is an Entry. */
ULONG WkPlat31ReadSettings(WK_PROFILE_FIRST first, WK_PROFILE_NEXT next, PULONG refused)
{
    ULONG taken = 0, lines = 0;
    PCSTR value = first(WK_PLAT31_SECTION, WK_PLAT31_KEY);
    *refused = 0;
    while (value && lines < WK_PLAT31_LINES) {
        ++lines;
        if (WkIni31AddLine(value)) {
            ++taken;
        } else {
            ++*refused;
            WkPlatDebug("WINWDM: a [WINWDM] Entry line was not taken: ");
            WkPlatDebug(value);
            WkPlatDebug("\r\n");
        }
        value = next(value, WK_PLAT31_KEY);
    }
    if (value) WkPlatDebug("WINWDM: [WINWDM] has more Entry lines than are read\r\n");
    return taken;
}

/* ------------------------------------------------ the maximum level */

static ULONG wdmLevel = WK_WDM_IMPLEMENTED;
static ULONG ndisCap;
static BOOLEAN capsPublished;
static BOOLEAN wdmOptedIn;

ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }
ULONG WkPlat31NdisCap(VOID) { return ndisCap; }

ULONG WkPlat31WdmImplemented(BOOLEAN optedIn)
{
    return optedIn ? WK_WDM_IMPLEMENTED_OPTED : WK_WDM_IMPLEMENTED;
}

BOOLEAN WkPlat31WdmOptedIn(VOID) { return wdmOptedIn; }

const WK_EXPORT *WkPlat31ApproximateTable(BOOLEAN optedIn, const WK_EXPORT *table)
{
    return optedIn ? table : NULL;
}

VOID WkPlat31ReadCaps(WK_PROFILE_FIRST first)
{
    unsigned notes;
    unsigned long value;
    PCSTR text;
    wdmLevel = WK_WDM_IMPLEMENTED;
    wdmOptedIn = FALSE;
    ndisCap = 0;
    /* The opt-in first, so that WdmMaxLevel is judged against what the
     * option implements (record 0042, sections 3.1 and 3.2). */
    text = first(WK_PLAT31_SECTION, WK_PLAT31_WDM_OPTIN_KEY);
    wdmOptedIn = (BOOLEAN)WkVerCapOptInIni(text, &notes);
    if (notes & WKVC_NOTE_NOT_UNDERSTOOD) {
        WkPlatDebug("WINWDM: [WINWDM] WdmApproximate is not 0 or 1, ignored: ");
        WkPlatDebug(text);
        WkPlatDebug("\r\n");
    } else if (wdmOptedIn && win3x()) {
        /* Windows 3.x's WDM 1.20 is release 2 (record 0042, section 3.1). */
        wdmOptedIn = FALSE;
        WkPlatDebug("WINWDM: [WINWDM] WdmApproximate is ignored on Windows 3.x\r\n");
    }
    text = first(WK_PLAT31_SECTION, WK_PLAT31_WDM_CAP_KEY);
    wdmLevel = WkVerCapFromText(WKVC_WDM, WkPlat31WdmImplemented(wdmOptedIn), text, &notes);
    if (notes & WKVC_NOTE_NOT_UNDERSTOOD) {
        WkPlatDebug("WINWDM: [WINWDM] WdmMaxLevel is not 1.0, 1.10 or 1.20, ignored: ");
        WkPlatDebug(text);
        WkPlatDebug("\r\n");
    } else if (notes & WKVC_NOTE_ABOVE) {
        WkPlatDebug("WINWDM: [WINWDM] WdmMaxLevel is above the level reported here (");
        WkPlatDebug(WkVerCapName(WKVC_WDM, WkPlat31WdmImplemented(wdmOptedIn)));
        WkPlatDebug("), ignored\r\n");
    } else if (notes & WKVC_NOTE_LOWERED) {
        WkPlatDebug("WINWDM: [WINWDM] WdmMaxLevel lowers the reported WDM level\r\n");
    }
    text = first(WK_PLAT31_SECTION, WK_PLAT31_NDIS_CAP_KEY);
    if (text) {
        if (WkVerCapParseText(WKVC_NDIS, text, &value)) {
            ndisCap = (ULONG)value;
        } else {
            WkPlatDebug("WINWDM: [WINWDM] NdisMaxLevel is not 5.0 or 5.1, ignored: ");
            WkPlatDebug(text);
            WkPlatDebug("\r\n");
        }
    }
}

VOID WkPlat31PublishCaps(VOID)
{
    WK_HKEY key;
    ULONG value;
    LONG error;
    if (capsPublished || platformKind == WK_PLATFORM_NONE) return;
    if (ndisCap) {
        value = ndisCap;
        error = WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &key);
        if (error == WK_ERROR_SUCCESS) {
            error = WkPlatRegSetValue(key, WK_PLAT31_NDIS_CAP_KEY, WK_INI31_TYPE_DWORD, &value, 4);
            WkPlatRegCloseKey(key);
        }
    } else {
        /* A key that is not there holds nothing stale; a value an earlier start left is taken
         * away, and its absence is as good as its deletion. */
        error = WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &key);
        if (error == WK_ERROR_FILE_NOT_FOUND) {
            error = WK_ERROR_SUCCESS;
        } else if (error == WK_ERROR_SUCCESS) {
            error = WkPlatRegDeleteValue(key, WK_PLAT31_NDIS_CAP_KEY);
            if (error == WK_ERROR_FILE_NOT_FOUND) error = WK_ERROR_SUCCESS;
            WkPlatRegCloseKey(key);
        }
    }
    /* Done only when it was: a refusal is asked again at the next devnode and at Init_Complete,
     * and logged each time, since a value left by an earlier start may then still be read. */
    if (error == WK_ERROR_SUCCESS) {
        capsPublished = TRUE;
        if (ndisCap) WkPlatDebug("WINWDM: NdisMaxLevel given to WKNDIS.SYS\r\n");
    } else {
        WkPlatDebug("WINWDM: NdisMaxLevel could not be given to WKNDIS.SYS; an older value may be left\r\n");
    }
}

ULONG WkPlat31Start(VOID)
{
    ULONG refused;
    if (platformAsked) return platformKind;
    platformAsked = TRUE;
    /* Get_VMM_Version is in VMM 3.0's table; it is the first call. */
    vmmVersion = WkVmmGetVersion() & 0xFFFF;
    platformKind = WkPlat31Choose(vmmVersion);
    if (platformKind == WK_PLATFORM_NONE) {
        WkPlatDebug("WINWDM: stage 2 not started: the VMM is not 3.x or 4.x\r\n");
        return WK_PLATFORM_NONE;
    }
    /* Both platforms: Get_Profile_String is in VMM 3.0's table and Device_Init
     * is the time it can be asked. */
    WkPlat31ReadCaps(WkVmm31ProfileFirst);
    if (win3x()) {
        WkPlat31ReadSettings(WkVmm31ProfileFirst, WkVmm31ProfileNext, &refused);
        WkPlatDebug("WINWDM: the Windows 3.x platform, settings from [WINWDM]\r\n");
        /* An initialisation service: the only time the area can be had. */
        dosArea = WkVmm31GlobalV86(WK_DOS31_AREA, WK_GVDA_PARA_ALIGN | WK_GVDA_ZERO_INIT);
        if (!dosArea) WkPlatDebug("WINWDM: no V86 area for the image reads\r\n");
    }
    return platformKind;
}

VOID WkPlat31Exit(VOID)
{
    if (win3x()) WkIni31Reset();
}

#ifdef WK_HOST_TEST
/* The host test starts the platform more than once. */
VOID WkPlat31TestReset(VOID)
{
    platformKind = WK_PLATFORM_NONE; platformAsked = FALSE; dosArea = 0;
    wdmLevel = WK_WDM_IMPLEMENTED; ndisCap = 0; capsPublished = FALSE; wdmOptedIn = FALSE;
}
#endif

/* ------------------------------------------------------------- frames */

/* System address space reserved, frames committed into it and taken out,
 * the range given back (record 0040, section 3.6: the reserved mappings;
 * and WkPlatMapFrames below). _PageReserve(PR_SYSTEM, pages, PR_FIXED)
 * (VMM.H, 1965 and 2355), _PageCommitPhys (1976), _PageDecommit (1967),
 * _PageFree of the reserved range. Refused on VMM 3.x, which has no
 * _PageReserve (record 0009, question 71). */
PVOID WkPlatReserve(ULONG count)
{
    ULONG linear;
    if (!count || win3x()) return NULL;
    linear = WkVmmPageReserve(PR_SYSTEM, count, PR_FIXED);
    if (linear == 0xffffffffUL || !linear) return NULL;
    return (PVOID)(ULONG_PTR)linear;
}

/* One commit per frame, since PC_INCR only serves a physically consecutive
 * run. The Windows 95 DDK KERNEL.DOC lists PC_WRITEABLE for _PageCommitPhys.
 * The caller has already locked the physical pages. */
BOOLEAN WkPlatCommitFrames(PVOID base, const ULONG *frames, ULONG count)
{
    ULONG page = (ULONG)(ULONG_PTR)base >> 12, i;
    if (!base || !count) return FALSE;
    for (i = 0; i < count; ++i)
        if (!WkVmmPageCommitPhys(page + i, 1, frames[i], PC_WRITEABLE)) {
            if (i) WkVmmPageDecommit(page, i, 0);
            return FALSE;
        }
    return TRUE;
}

VOID WkPlatDecommit(PVOID base, ULONG count)
{
    if (base && count) WkVmmPageDecommit((ULONG)(ULONG_PTR)base >> 12, count, 0);
}

VOID WkPlatRelease(PVOID base)
{
    if (base) WkVmmPageFree((ULONG)(ULONG_PTR)base, 0);
}

/* Scattered frames mapped at a range of their own. */
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count)
{
    PVOID linear = WkPlatReserve(count);
    if (!linear) return NULL;
    if (!WkPlatCommitFrames(linear, frames, count)) {
        WkPlatRelease(linear);
        return NULL;
    }
    return linear;
}

VOID WkPlatUnmapFrames(PVOID address, ULONG count)
{
    if (!address) return;
    WkPlatDecommit(address, count);
    WkPlatRelease(address);
}

/* ----------------------------------------------------------- registry */

/* VMM 3.x: the settings; otherwise the VMM's registry, as before the
 * platform is chosen. */
typedef struct {
    WK_HKEY Parent;
    PCSTR Subkey;
    WK_HKEY *Result;
} WK_REG_OPEN;

typedef struct {
    WK_HKEY Key;
    PCSTR Name;
    PULONG Type;
    PVOID Data;
    PULONG Bytes;
} WK_REG_QUERY;

static LONG nativeRegOpen(PVOID context)
{
    WK_REG_OPEN *open = context;
    return WkVmmRegOpenKey(open->Parent, open->Subkey, open->Result);
}

static LONG nativeRegQuery(PVOID context)
{
    WK_REG_QUERY *query = context;
    return WkVmmRegQueryValueEx(query->Key, query->Name, NULL, query->Type, query->Data, query->Bytes);
}

static LONG nativeRegClose(PVOID context)
{
    return WkVmmRegCloseKey(*(WK_HKEY *)context);
}

LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    LONG error;
    if (win3x()) return WkIni31RegOpenKey(parent, subkey, result);
    error = WkVmmRegOpenKey(parent, subkey, result);
    if (error == WK_ERROR_LOCK_FAILED) {
        /* Retail can refuse the registry mutex in the hosted scheduler.
         * The same service can run in an ordinary VMM thread. */
        WK_REG_OPEN open = { parent, subkey, result };
        if (WkFileCallNative(nativeRegOpen, &open, &error) && error == WK_ERROR_SUCCESS)
            WkPlatDebug("WINWDM: VMM _RegOpenKey succeeded on native worker\r\n");
    }
    /* Keep the VMM error and the translated path visible before ZwOpenKey
     * maps an unfamiliar error to STATUS_UNSUCCESSFUL. */
    if (error != WK_ERROR_SUCCESS && error != WK_ERROR_FILE_NOT_FOUND) {
        static const char digits[] = "0123456789abcdef";
        char code[9];
        unsigned i;
        for (i = 0; i < 8; ++i) code[i] = digits[((ULONG)error >> (28 - 4 * i)) & 15];
        code[8] = 0;
        WkPlatDebug("WINWDM: VMM _RegOpenKey failed: ");
        WkPlatDebug(code);
        WkPlatDebug(" ");
        WkPlatDebug(subkey ? subkey : "");
        WkPlatDebug("\r\n");
    }
    return error;
}
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    if (win3x()) return WkIni31RegCreateKey(parent, subkey, result);
    return WkVmmRegCreateKey(parent, subkey, result);
}
LONG WkPlatRegFlushKey(WK_HKEY key) { return win3x() ? 1 : WkVmmRegFlushKey(key); }
LONG WkPlatRegCloseKey(WK_HKEY key)
{
    LONG error;
    if (win3x()) return WkIni31RegCloseKey(key);
    error = WkVmmRegCloseKey(key);
    if (error == WK_ERROR_LOCK_FAILED) WkFileCallNative(nativeRegClose, &key, &error);
    return error;
}
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    LONG error;
    if (win3x()) return WkIni31RegQueryValue(key, name, type, data, bytes);
    error = WkVmmRegQueryValueEx(key, name, NULL, type, data, bytes);
    if (error == WK_ERROR_LOCK_FAILED) {
        WK_REG_QUERY query = { key, name, type, data, bytes };
        WkFileCallNative(nativeRegQuery, &query, &error);
    }
    return error;
}
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    if (win3x()) return WkIni31RegSetValue(key, name, type, data, bytes);
    return WkVmmRegSetValueEx(key, name, 0, type, data, bytes);
}
LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name) { return win3x() ? WkIni31RegDeleteValue(key, name) : WkVmmRegDeleteValue(key, name); }
LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey) { return win3x() ? WkIni31RegDeleteKey(parent, subkey) : WkVmmRegDeleteKey(parent, subkey); }
LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    if (win3x()) return WkIni31RegEnumKey(key, index, name, chars);
    return WkVmmRegEnumKey(key, index, name, chars);
}
LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG type, PVOID data, PULONG bytes)
{
    if (win3x()) return WkIni31RegEnumValue(key, index, name, nameChars, type, data, bytes);
    return WkVmmRegEnumValue(key, index, name, nameChars, NULL, type, data, bytes);
}

/* ------------------------------------------------- the image reads */

static ULONG dosCall(ULONG ax, ULONG bx, ULONG cx, ULONG dx, WK_DOS31 *r)
{
    r->Eax = ax;
    r->Ebx = bx;
    r->Ecx = cx;
    r->Edx = dx;
    r->Ds = (ULONG)(dosArea >> 4) & 0xFFFF;   /* paragraph aligned: offset 0 */
    return WkDos31Int21(r);
}

BOOLEAN WkPlat31ReadFile(PCSTR path, PUCHAR *bytes, PULONG size)
{
    PUCHAR area = (PUCHAR)dosArea, out = NULL;
    WK_DOS31 r;
    ULONG handle, total, done = 0, n;
    *bytes = NULL;
    *size = 0;
    if (!win3x() || !dosArea) return FALSE;
    for (n = 0; path[n]; ++n) if (n + 1 >= WK_DOS31_PATH) return FALSE;
    for (n = 0; n <= WK_DOS31_PATH - 1; ++n) { area[WK_DOS31_BLOCK + n] = (UCHAR)path[n]; if (!path[n]) break; }
    if (dosCall(0x3D00, 0, 0, WK_DOS31_BLOCK, &r)) return FALSE;   /* open, read only */
    handle = r.Eax & 0xFFFF;
    /* The size: the end by 4202h, then back to the start. */
    if (dosCall(0x4202, handle, 0, 0, &r)) goto close;
    total = ((r.Edx & 0xFFFF) << 16) | (r.Eax & 0xFFFF);
    if (dosCall(0x4200, handle, 0, 0, &r)) goto close;
    if (!total || total > 8UL * 1024 * 1024) goto close;
    out = WkPoolAllocate(total);
    if (!out) goto close;
    while (done < total) {
        ULONG want = total - done > WK_DOS31_BLOCK ? WK_DOS31_BLOCK : total - done;
        if (dosCall(0x3F00, handle, want, 0, &r)) break;
        n = r.Eax & 0xFFFF;
        if (!n || n > want) break;
        for (want = 0; want < n; ++want) out[done + want] = area[want];
        done += n;
    }
close:
    dosCall(0x3E00, handle, 0, 0, &r);
    if (!out || done != total) {
        WkPoolFree(out);
        return FALSE;
    }
    *bytes = out;
    *size = total;
    return TRUE;
}
