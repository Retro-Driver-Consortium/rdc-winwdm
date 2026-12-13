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
BOOLEAN WkPlat31IsWindows95(VOID)
{
    ULONG version = WkPlat31VmmVersion();
    return version >= 0x0400 && version < 0x040A;
}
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
            WkPlatDebugPair("WINWDM: a [WINWDM] Entry line was not taken: ",
                "WINWDM: a [WINWDM] Entry line was not taken\r\n");
            WkPlatDebugPort(value);
            WkPlatDebugPort("\r\n");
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
static ULONG bootIgnoreLevels;
static ULONG wdmOption;
static BOOLEAN bootNdis6Disabled;

ULONG WkPlat31WdmLevel(VOID) { return wdmLevel; }
ULONG WkPlat31NdisCap(VOID) { return ndisCap; }

ULONG WkPlat31WdmImplemented(ULONG option)
{
    switch (option) {
    case WK_WDM_IMPLEMENTED_600: return WK_WDM_IMPLEMENTED_600;
    case WK_WDM_IMPLEMENTED_OPTED: return WK_WDM_IMPLEMENTED_OPTED;
    default: return WK_WDM_IMPLEMENTED;
    }
}

ULONG WkPlat31WdmOptedIn(VOID) { return wdmOption; }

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
    ndisCap = 0;
    /* The opt-in first, so that WdmMaxLevel is judged against what the
     * option implements (record 0042, sections 3.1 and 3.2). */
    text = first(WK_PLAT31_SECTION, WK_PLAT31_WDM_OPTIN_KEY);
    wdmOption = (ULONG)WkVerCapOptInIniLevel(text, &notes);
    if (notes & WKVC_NOTE_NOT_UNDERSTOOD) {
        WkPlatDebugPair("WINWDM: [WINWDM] WdmApproximate is not 0, 1 or 2, ignored: ",
            "WINWDM: [WINWDM] WdmApproximate is not 0, 1 or 2, ignored\r\n");
        WkPlatDebugPort(text);
        WkPlatDebugPort("\r\n");
    } else if (wdmOption && win3x()) {
        /* Windows 3.x's WDM 1.20 is release 2 (record 0042, section 3.1). */
        wdmOption = 0;
        WkPlatDebug("WINWDM: [WINWDM] WdmApproximate is ignored on Windows 3.x\r\n");
    } else if (wdmOption == WK_WDM_IMPLEMENTED_600 && !WkPlat31IsWindows95()) {
        wdmOption = 0;
        WkPlatDebug("WINWDM: [WINWDM] WdmApproximate=2 is only available on Windows 95\r\n");
    }
    text = first(WK_PLAT31_SECTION, WK_PLAT31_WDM_CAP_KEY);
    wdmLevel = WkVerCapFromText(WKVC_WDM, WkPlat31WdmImplemented(wdmOption), text, &notes);
    /* Without the 6.00 option this spelling was unknown in v1.3. */
    if (wdmOption != WK_WDM_IMPLEMENTED_600 && (notes & WKVC_NOTE_ABOVE) &&
        WkVerCapParseText(WKVC_WDM, text, &value) && value == WK_WDM_IMPLEMENTED_600)
        notes = WKVC_NOTE_NOT_UNDERSTOOD;
    if (notes & WKVC_NOTE_NOT_UNDERSTOOD) {
        if (wdmOption == WK_WDM_IMPLEMENTED_600)
            WkPlatDebugPair("WINWDM: [WINWDM] WdmMaxLevel is not 1.0, 1.05, 1.10, 1.20 or 6.00, ignored: ",
                "WINWDM: [WINWDM] WdmMaxLevel is not 1.0, 1.05, 1.10, 1.20 or 6.00, ignored\r\n");
        else
            WkPlatDebugPair("WINWDM: [WINWDM] WdmMaxLevel is not 1.0, 1.05, 1.10 or 1.20, ignored: ",
                "WINWDM: [WINWDM] WdmMaxLevel is not 1.0, 1.05, 1.10 or 1.20, ignored\r\n");
        WkPlatDebugPort(text);
        WkPlatDebugPort("\r\n");
    } else if (notes & WKVC_NOTE_ABOVE) {
        WkPlatDebug("WINWDM: [WINWDM] WdmMaxLevel is above the level reported here (");
        WkPlatDebug(WkVerCapName(WKVC_WDM, WkPlat31WdmImplemented(wdmOption)));
        WkPlatDebug("), ignored\r\n");
    } else if (notes & WKVC_NOTE_LOWERED) {
        WkPlatDebug("WINWDM: [WINWDM] WdmMaxLevel lowers the reported WDM level\r\n");
    }
    text = first(WK_PLAT31_SECTION, WK_PLAT31_NDIS_CAP_KEY);
    if (text) {
        if (WkVerCapParseText(WKVC_NDIS, text, &value)) {
            ndisCap = (ULONG)value;
        } else {
            WkPlatDebugPair("WINWDM: [WINWDM] NdisMaxLevel is not a supported NDIS level, ignored: ",
                "WINWDM: [WINWDM] NdisMaxLevel is not a supported NDIS level, ignored\r\n");
            WkPlatDebugPort(text);
            WkPlatDebugPort("\r\n");
        }
    }
}

/* Verify the mirror and capture the override while the native control stack
 * has the key open. The hosted library may run before the worker starts. */
static BOOLEAN captureBootLevels(WK_HKEY key)
{
    ULONG cap = 0, ignore = 0, type = 0, bytes = sizeof(cap);
    LONG error = WkPlatRegQueryValue(key, WK_PLAT31_NDIS_CAP_KEY, &type, &cap, &bytes);
    if (ndisCap ? (error != WK_ERROR_SUCCESS || type != WK_INI31_TYPE_DWORD ||
                   bytes != sizeof(cap) || cap != ndisCap) : error != WK_ERROR_FILE_NOT_FOUND) {
        WkPlatDebug("WINWDM: NdisMaxLevel read-back did not match publication; keeping SYSTEM.INI setting\r\n");
        return FALSE;
    }
    bytes = sizeof(ignore);
    error = WkPlatRegQueryValue(key, "IgnoreLevels", &type, &ignore, &bytes);
    if (error == WK_ERROR_MORE_DATA ||
        (error == WK_ERROR_SUCCESS && (type != WK_INI31_TYPE_DWORD || bytes != sizeof(ignore)))) {
        WkPlatDebug("WINWDM: IgnoreLevels is not a four-byte DWORD, ignored\r\n");
        ignore = 0;
    } else if (error == WK_ERROR_FILE_NOT_FOUND) {
        ignore = 0;
    } else if (error != WK_ERROR_SUCCESS) {
        WkPlatDebug("WINWDM: IgnoreLevels read failed; keeping SYSTEM.INI setting\r\n");
        return FALSE;
    }
    bootIgnoreLevels = ignore == 1;
    return TRUE;
}

VOID WkPlat95BootNdisLevels(PULONG cap, PULONG ignore)
{
    *cap = ndisCap;
    *ignore = bootIgnoreLevels;
}

BOOLEAN WkPlat95BootNdis6Disabled(VOID) { return bootNdis6Disabled; }

VOID WkPlat31PublishCaps(VOID)
{
    WK_HKEY key;
    ULONG value = ndisCap;
    LONG error;
    BOOLEAN captured = TRUE;
    if (capsPublished || platformKind == WK_PLATFORM_NONE) return;
    bootIgnoreLevels = 0;
    bootNdis6Disabled = FALSE;
    error = ndisCap ? WkPlatRegCreateKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &key)
                    : WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE, WK_PLAT31_HOST_KEY, &key);
    if (error == WK_ERROR_SUCCESS) {
        if (ndisCap) {
            error = WkPlatRegSetValue(key, WK_PLAT31_NDIS_CAP_KEY, WK_INI31_TYPE_DWORD, &value, sizeof(value));
        } else {
            error = WkPlatRegDeleteValue(key, WK_PLAT31_NDIS_CAP_KEY);
        }
        if (!win3x() && (error == WK_ERROR_SUCCESS || (!ndisCap && error == WK_ERROR_FILE_NOT_FOUND))) {
            captured = captureBootLevels(key);
            if (!ndisCap && error == WK_ERROR_SUCCESS && captured)
                WkPlatDebug("WINWDM: stale NdisMaxLevel removed\r\n");
        }
        if (!win3x()) {
            ULONG disabled = 0, type = 0, bytes = sizeof(disabled);
            bootNdis6Disabled = WkPlatRegQueryValue(key, "WkNdis6Disabled", &type,
                &disabled, &bytes) == WK_ERROR_SUCCESS && type == WK_INI31_TYPE_DWORD &&
                bytes == sizeof(disabled) && disabled == 1;
        }
        if (!ndisCap && error == WK_ERROR_FILE_NOT_FOUND) error = WK_ERROR_SUCCESS;
        WkPlatRegCloseKey(key);
    } else if (!ndisCap && error == WK_ERROR_FILE_NOT_FOUND) {
        error = WK_ERROR_SUCCESS;
    }
    if (error == WK_ERROR_SUCCESS) {
        capsPublished = captured;
        if (ndisCap && captured) WkPlatDebug("WINWDM: NdisMaxLevel published to the host key\r\n");
    } else {
        WkPlatDebug("WINWDM: NdisMaxLevel publication failed; an older value may be left\r\n");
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
    wdmLevel = WK_WDM_IMPLEMENTED; ndisCap = 0; capsPublished = FALSE; wdmOption = 0;
    bootIgnoreLevels = 0;
    bootNdis6Disabled = FALSE;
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

ULONG WK_CDECL WkVmmPageModifyPermissions(ULONG page, ULONG count, ULONG andFlags, ULONG orFlags);
ULONG WK_CDECL WkVmmSupervisorWriteProtect(VOID);

/* Windows 95 DDK VMM.H: _PageModifyPermissions and PC_WRITEABLE.
 * A read-only PTE cannot constrain supervisor writes with CR0.WP clear. */
BOOLEAN WkPlatProtectFrames(PVOID base, ULONG count, BOOLEAN writable)
{
    if (win3x() || !base || !count || (!writable && !WkVmmSupervisorWriteProtect()))
        return FALSE;
    return WkVmmPageModifyPermissions((ULONG)(ULONG_PTR)base >> 12, count, 0,
        writable ? PC_WRITEABLE : 0) != 0xffffffffUL;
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
typedef enum {
    REG_OPEN, REG_CREATE, REG_CLOSE, REG_FLUSH, REG_QUERY, REG_SET,
    REG_DELETE_VALUE, REG_DELETE_KEY, REG_ENUM_KEY, REG_ENUM_VALUE
} WK_REG_OPERATION;

typedef struct {
    WK_REG_OPERATION Operation;
    WK_HKEY Key;
    PCSTR Name;
    WK_HKEY *Opened;
    ULONG Index, Length, Type;
    const VOID *Value;
    PSTR NameBuffer;
    PULONG NameChars, ReadType;
    PVOID Data;
    PULONG Bytes;
} WK_REG_CALL;

static LONG nativeRegistry(PVOID context)
{
    WK_REG_CALL *r = context;
    switch (r->Operation) {
    case REG_OPEN: return WkVmmRegOpenKey(r->Key, r->Name, r->Opened);
    case REG_CREATE: return WkVmmRegCreateKey(r->Key, r->Name, r->Opened);
    case REG_CLOSE: return WkVmmRegCloseKey(r->Key);
    case REG_FLUSH: return WkVmmRegFlushKey(r->Key);
    case REG_QUERY: return WkVmmRegQueryValueEx(r->Key, r->Name, NULL, r->ReadType, r->Data, r->Bytes);
    case REG_SET: return WkVmmRegSetValueEx(r->Key, r->Name, 0, r->Type, r->Value, r->Length);
    case REG_DELETE_VALUE: return WkVmmRegDeleteValue(r->Key, r->Name);
    case REG_DELETE_KEY: return WkVmmRegDeleteKey(r->Key, r->Name);
    case REG_ENUM_KEY: return WkVmmRegEnumKey(r->Key, r->Index, r->NameBuffer, r->Length);
    case REG_ENUM_VALUE: return WkVmmRegEnumValue(r->Key, r->Index, r->NameBuffer, r->NameChars, NULL, r->ReadType, r->Data, r->Bytes);
    }
    return WK_ERROR_GEN_FAILURE;
}

static LONG registryCall(WK_REG_CALL *request)
{
    LONG error = nativeRegistry(request);
    if (error == WK_ERROR_LOCK_FAILED && WkSchedInThread()) {
        /* The hosted scheduler may be refused the registry mutex. A retry
         * can run in an ordinary VMM thread once the worker has run. */
        if (!WkFileCallNative(nativeRegistry, request, &error))
            WkPlatDebug("WINWDM: VMM registry native worker retry skipped\r\n");
        else if (error == WK_ERROR_SUCCESS)
            WkPlatDebug("WINWDM: VMM registry retry succeeded on native worker\r\n");
        else
            WkPlatDebug("WINWDM: VMM registry retry failed on native worker\r\n");
    }
    return error;
}

LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    WK_REG_CALL request = {0};
    LONG error;
    if (win3x()) return WkIni31RegOpenKey(parent, subkey, result);
    request.Operation = REG_OPEN;
    request.Key = parent;
    request.Name = subkey;
    request.Opened = result;
    error = registryCall(&request);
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
        WkPlatDebugPort(" ");
        WkPlatDebugPort(subkey ? subkey : "");
        WkPlatDebug("\r\n");
    }
    return error;
}

LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    WK_REG_CALL request = {0};
    if (win3x()) return WkIni31RegCreateKey(parent, subkey, result);
    request.Operation = REG_CREATE;
    request.Key = parent;
    request.Name = subkey;
    request.Opened = result;
    return registryCall(&request);
}

static LONG registryKeyCall(WK_REG_OPERATION operation, WK_HKEY key, PCSTR name)
{
    WK_REG_CALL request = {0};
    request.Operation = operation;
    request.Key = key;
    request.Name = name;
    return registryCall(&request);
}

LONG WkPlatRegFlushKey(WK_HKEY key) { return win3x() ? 1 : registryKeyCall(REG_FLUSH, key, NULL); }
LONG WkPlatRegCloseKey(WK_HKEY key) { return win3x() ? WkIni31RegCloseKey(key) : registryKeyCall(REG_CLOSE, key, NULL); }

LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    WK_REG_CALL request = {0};
    if (win3x()) return WkIni31RegQueryValue(key, name, type, data, bytes);
    request.Operation = REG_QUERY;
    request.Key = key;
    request.Name = name;
    request.ReadType = type;
    request.Data = data;
    request.Bytes = bytes;
    return registryCall(&request);
}

LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    WK_REG_CALL request = {0};
    if (win3x()) return WkIni31RegSetValue(key, name, type, data, bytes);
    request.Operation = REG_SET;
    request.Key = key;
    request.Name = name;
    request.Type = type;
    request.Value = data;
    request.Length = bytes;
    return registryCall(&request);
}

LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name)
{
    return win3x() ? WkIni31RegDeleteValue(key, name) : registryKeyCall(REG_DELETE_VALUE, key, name);
}

LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey)
{
    return win3x() ? WkIni31RegDeleteKey(parent, subkey) : registryKeyCall(REG_DELETE_KEY, parent, subkey);
}

LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    WK_REG_CALL request = {0};
    if (win3x()) return WkIni31RegEnumKey(key, index, name, chars);
    request.Operation = REG_ENUM_KEY;
    request.Key = key;
    request.Index = index;
    request.NameBuffer = name;
    request.Length = chars;
    return registryCall(&request);
}

LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG type, PVOID data, PULONG bytes)
{
    WK_REG_CALL request = {0};
    if (win3x()) return WkIni31RegEnumValue(key, index, name, nameChars, type, data, bytes);
    request.Operation = REG_ENUM_VALUE;
    request.Key = key;
    request.Index = index;
    request.NameBuffer = name;
    request.NameChars = nameChars;
    request.ReadType = type;
    request.Data = data;
    request.Bytes = bytes;
    return registryCall(&request);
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
