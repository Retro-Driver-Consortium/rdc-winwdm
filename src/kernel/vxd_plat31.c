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

/* Values from the Windows 98 SE DDK's VMM.H. */
#define PR_SYSTEM 0x80080000UL
#define PR_FIXED 0x00000008UL
#define PC_FIXED 0x00000008UL
#define PC_WRITEABLE 0x00020000UL

ULONG WK_CDECL WkVmmGetVersion(VOID);
ULONG WK_CDECL WkVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkVmmPageReserve(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmPageDecommit(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG physicalPage, ULONG flags);
LONG WK_CDECL WkVmmRegOpenKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WK_CDECL WkVmmRegCreateKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WK_CDECL WkVmmRegCloseKey(WK_HKEY key);
LONG WK_CDECL WkVmmRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars);
LONG WK_CDECL WkVmmRegDeleteValue(WK_HKEY key, PCSTR name);
LONG WK_CDECL WkVmmRegDeleteKey(WK_HKEY key, PCSTR subkey);
LONG WK_CDECL WkVmmRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG reserved,
    PULONG type, PVOID data, PULONG bytes);
LONG WK_CDECL WkVmmRegQueryValueEx(WK_HKEY key, PCSTR name, PULONG reserved, PULONG type, PVOID data, PULONG bytes);
LONG WK_CDECL WkVmmRegSetValueEx(WK_HKEY key, PCSTR name, ULONG reserved, ULONG type, const VOID *data, ULONG bytes);

/* The platform, chosen once at stage 2's start (record 0009, section 3.1). */
static ULONG platformKind = WK_PLATFORM_NONE;
static BOOLEAN platformAsked;
ULONG WkPlatKind(VOID) { return platformKind; }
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

ULONG WkPlat31Start(VOID)
{
    ULONG refused;
    if (platformAsked) return platformKind;
    platformAsked = TRUE;
    /* Get_VMM_Version is in VMM 3.0's table; it is the first call. */
    platformKind = WkPlat31Choose(WkVmmGetVersion());
    if (platformKind == WK_PLATFORM_NONE) {
        WkPlatDebug("WINWDM: stage 2 not started: the VMM is not 3.x or 4.x\r\n");
        return WK_PLATFORM_NONE;
    }
    if (win3x()) {
        WkPlat31ReadSettings(WkVmm31ProfileFirst, WkVmm31ProfileNext, &refused);
        WkPlatDebug("WINWDM: the Windows 3.x platform, settings from [WINWDM]\r\n");
        /* An initialisation service: the only time the area can be had. */
        dosArea = WkVmm31GlobalV86(WK_DOS31_AREA, WK_GVDA_PARA_ALIGN | WK_GVDA_ZERO_INIT);
        if (!dosArea) WkPlatDebug("WINWDM: no V86 area for the image reads\r\n");
    }
    return platformKind;
}

static VOID forgetRuns31(VOID);

VOID WkPlat31Exit(VOID)
{
    if (win3x()) {
        WkIni31Reset();
        forgetRuns31();
    }
}

#ifdef WK_HOST_TEST
/* The host test starts the platform more than once. */
VOID WkPlat31TestReset(VOID) { platformKind = WK_PLATFORM_NONE; platformAsked = FALSE; dosArea = 0; forgetRuns31(); }
#endif

/* ------------------------------------------------------------- frames */

/* VMM 3.x has no _PageReserve, so scattered frames are refused there; a
 * physically consecutive run is mapped by _MapPhysToLinear, a service of
 * VMM 3.0's table (record 0009, question 71's (a)). The VMM gives no way to
 * undo that mapping, so each run mapped is kept and given again to a later
 * mapping inside it, and the pages so mapped are bounded. */
typedef struct WK_RUN31 {
    struct WK_RUN31 *Next;
    ULONG Frame, Count;
    PUCHAR Linear;
} WK_RUN31;
static WK_RUN31 *runs31;
static ULONG runPages31;

/* System_Exit: the records go; the mappings stay, as the VMM keeps them. */
static VOID forgetRuns31(VOID)
{
    while (runs31) {
        WK_RUN31 *run = runs31;
        runs31 = run->Next;
        WkPoolFree(run);
    }
    runPages31 = 0;
}

static PVOID keptRun31(ULONG frame, ULONG count)
{
    WK_RUN31 *run;
    PVOID found = NULL;
    ULONG token = WkPlatDisable();
    for (run = runs31; run && !found; run = run->Next)
        if (frame >= run->Frame && count <= run->Count && frame - run->Frame <= run->Count - count)
            found = run->Linear + (frame - run->Frame) * 4096UL;
    WkPlatRestore(token);
    return found;
}

static PVOID mapRun31(const ULONG *frames, ULONG count)
{
    WK_RUN31 *run;
    PVOID linear;
    ULONG i, token;
    /* Frames are of a 32-bit physical space: 100000h frames, none above. */
    if (count > 0x100000UL || frames[0] > 0x100000UL - count) return NULL;
    for (i = 1; i < count; ++i)
        if (frames[i] != frames[0] + i) {
            WkPlatDebug("WINWDM: MmMapLockedPages refused on Windows 3.x: the frames are not consecutive\r\n");
            return NULL;
        }
    linear = keptRun31(frames[0], count);
    if (linear) return linear;
    if (count > WK_PLAT31_MAP_PAGES - runPages31) {
        WkPlatDebug("WINWDM: MmMapLockedPages refused on Windows 3.x: the pages it may map are used\r\n");
        return NULL;
    }
    run = WkPoolAllocate(sizeof(*run));
    if (!run) return NULL;
    linear = WkPlatMapPhysical(frames[0] << 12, count << 12);
    if (!linear) {
        WkPoolFree(run);
        return NULL;
    }
    run->Frame = frames[0];
    run->Count = count;
    run->Linear = linear;
    token = WkPlatDisable();
    run->Next = runs31;
    runs31 = run;
    runPages31 += count;
    WkPlatRestore(token);
    return linear;
}

/* Scattered frames: one commit per frame, since PC_INCR only serves a
 * physically consecutive run. */
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count)
{
    ULONG linear, page, i;
    if (!count) return NULL;
    if (win3x()) return mapRun31(frames, count);
    linear = WkVmmPageReserve(PR_SYSTEM, count, PR_FIXED);
    if (linear == 0xffffffffUL || !linear) return NULL;
    page = linear >> 12;
    for (i = 0; i < count; ++i)
        if (!WkVmmPageCommitPhys(page + i, 1, frames[i], PC_FIXED | PC_WRITEABLE)) {
            if (i) WkVmmPageDecommit(page, i, 0);
            WkVmmPageFree(linear, 0);
            return NULL;
        }
    return (PVOID)(ULONG_PTR)linear;
}

VOID WkPlatUnmapFrames(PVOID address, ULONG count)
{
    /* On VMM 3.x the run stays mapped and kept for the next mapping in it. */
    if (!address || win3x()) return;
    WkVmmPageDecommit((ULONG)(ULONG_PTR)address >> 12, count, 0);
    WkVmmPageFree((ULONG)(ULONG_PTR)address, 0);
}

/* ----------------------------------------------------------- registry */

/* VMM 3.x: the settings; otherwise the VMM's registry, as before the
 * platform is chosen. */
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    if (win3x()) return WkIni31RegOpenKey(parent, subkey, result);
    return WkVmmRegOpenKey(parent, subkey, result);
}
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    if (win3x()) return WkIni31RegCreateKey(parent, subkey, result);
    return WkVmmRegCreateKey(parent, subkey, result);
}
LONG WkPlatRegCloseKey(WK_HKEY key) { return win3x() ? WkIni31RegCloseKey(key) : WkVmmRegCloseKey(key); }
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    if (win3x()) return WkIni31RegQueryValue(key, name, type, data, bytes);
    return WkVmmRegQueryValueEx(key, name, NULL, type, data, bytes);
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
