/* KMDF loader bindings for the NDIS 6.20 stub (records 0089 and 0101).
 * WDK 7.1 lib/wdf/kmdf/{i386,amd64}/1.9/wdfldr.lib gives the PE
 * export names and the x86 stdcall sizes, as for the Windows 2000 stub.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/pebind.h"
#include "wkn6trace.h"

#if !defined(WKN6_OWN_KMDF) || defined(WKN6_TRACE)
typedef NTSTATUS (NTAPI *WDF_CLASS)(PVOID, PVOID, PVOID);
/* WdfVersionUnbindClass returns VOID (WDK 7.1 wdfldr.lib). */
typedef VOID (NTAPI *WDF_UNBIND_CLASS)(PVOID, PVOID, PVOID);

#ifdef WKN6_OWN_KMDF
typedef NTSTATUS (NTAPI *WDF_BIND)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID, PVOID *);
typedef NTSTATUS (NTAPI *WDF_UNBIND)(PUNICODE_STRING, PVOID, PVOID);

/* Each stub instance binds its vendor's IAT before calling DriverEntry. The
 * boot owner keeps these addresses valid through the vendor's unload. */
static PVOID ownBind, ownUnbind, ownBindClass, ownUnbindClass;
#define WdfVersionBind ((WDF_BIND)ownBind)
#define WdfVersionUnbind ((WDF_UNBIND)ownUnbind)
#define WDF_BIND_CLASS_ADDRESS ownBindClass
#define WDF_UNBIND_CLASS_ADDRESS ownUnbindClass
#else
#define WDF_BIND_CLASS_ADDRESS findWdfClass("WdfVersionBindClass")
#define WDF_UNBIND_CLASS_ADDRESS findWdfClass("WdfVersionUnbindClass")
#ifdef WKN6_TEST
#define WKN6_WDF_IMPORT
#else
#define WKN6_WDF_IMPORT __declspec(dllimport)
#endif

WKN6_WDF_IMPORT NTSTATUS NTAPI WdfVersionBind(PDRIVER_OBJECT, PUNICODE_STRING, PVOID, PVOID *);
WKN6_WDF_IMPORT NTSTATUS NTAPI WdfVersionUnbind(PUNICODE_STRING, PVOID, PVOID);

#ifndef WKN6_WDF_BIND_ADDRESS
#define WKN6_WDF_BIND_ADDRESS ((const unsigned char *)(ULONG_PTR)&WdfVersionBind)
#endif

static const unsigned char *systemWdfBase;
static ULONG systemWdfSize;

void WkN6SetSystemWdfImage(const unsigned char *base, ULONG size)
{
    systemWdfBase = base;
    systemWdfSize = size;
}

static PVOID findWdfClass(const char *name)
{
    const unsigned char *bind = WKN6_WDF_BIND_ADDRESS;
    ULONG_PTR base = (ULONG_PTR)systemWdfBase;
    ULONG_PTR address = (ULONG_PTR)bind;

    /* The static import holds the provider loaded. Check the mapped span
     * before reading its headers, and verify the export identifies it. */
    if (!base || address < base || address - base >= systemWdfSize ||
        WkPbFindExportMapped(systemWdfBase, systemWdfSize, "WdfVersionBind") != bind)
        return NULL;
    return (PVOID)WkPbFindExportMapped(systemWdfBase, systemWdfSize, name);
}

#endif

static NTSTATUS callWdfClass(PVOID bindInfo, PVOID globals, PVOID classInfo)
{
    WDF_CLASS entry = (WDF_CLASS)(ULONG_PTR)WDF_BIND_CLASS_ADDRESS;

    if (entry) return entry(bindInfo, globals, classInfo);
#ifdef WKN6_TRACE
    WkN6SysTrace("WKN6T: wdf class export absent\n");
#endif
    return STATUS_NOT_SUPPORTED;
}

#ifdef WK6_INIT_TRACE
#define WDF_TRACE_ENTER(name) WK6_INIT_ENTER(name)
#define WDF_TRACE_RESULT(name, status) WK6_INIT_RESULT(name, status)
#else
#define WDF_TRACE_ENTER(name) WK6_TRACE_CALL(name)
#define WDF_TRACE_RESULT(name, status) WK6_TRACE_STATUS("ret " name, status)
#endif

#ifdef WKN6_TRACE
static NTSTATUS NTAPI traceWdfVersionBind(PDRIVER_OBJECT object, PUNICODE_STRING path,
    PVOID info, PVOID *globals)
{
    NTSTATUS status;
    WDF_TRACE_ENTER("WdfVersionBind");
    status = WdfVersionBind(object, path, info, globals);
    WDF_TRACE_RESULT("WdfVersionBind", status);
    return status;
}

static NTSTATUS NTAPI traceWdfVersionUnbind(PUNICODE_STRING path, PVOID info, PVOID globals)
{
    NTSTATUS status;
    WDF_TRACE_ENTER("WdfVersionUnbind");
    status = WdfVersionUnbind(path, info, globals);
    WDF_TRACE_RESULT("WdfVersionUnbind", status);
    return status;
}

#define WDF_ENTRY(name) { #name, (PVOID)&trace##name }
#else
#define WDF_ENTRY(name) { #name, (PVOID)&name }
#endif

static NTSTATUS NTAPI bindWdfClass(PVOID bindInfo, PVOID globals, PVOID classInfo)
{
    NTSTATUS status;
    WDF_TRACE_ENTER("WdfVersionBindClass");
    status = callWdfClass(bindInfo, globals, classInfo);
    WDF_TRACE_RESULT("WdfVersionBindClass", status);
    return status;
}

static VOID NTAPI unbindWdfClass(PVOID bindInfo, PVOID globals, PVOID classInfo)
{
    WDF_UNBIND_CLASS entry = (WDF_UNBIND_CLASS)(ULONG_PTR)WDF_UNBIND_CLASS_ADDRESS;

    WK6_TRACE_CALL("WdfVersionUnbindClass");
    if (entry) {
        entry(bindInfo, globals, classInfo);
        return;
    }
#ifdef WKN6_TRACE
    WkN6SysTrace("WKN6T: wdf class export absent\n");
#endif
}

#ifdef WKN6_OWN_KMDF
PVOID WkN6TraceOwnWdf(const char *name, PVOID address)
{
    static const struct {
        const char *Name;
        PVOID Wrapper;
        PVOID *Address;
    } wrappers[] = {
        { "WdfVersionBind", (PVOID)&traceWdfVersionBind, &ownBind },
        { "WdfVersionUnbind", (PVOID)&traceWdfVersionUnbind, &ownUnbind },
        { "WdfVersionBindClass", (PVOID)&bindWdfClass, &ownBindClass },
        { "WdfVersionUnbindClass", (PVOID)&unbindWdfClass, &ownUnbindClass }
    };
    unsigned i;

    for (i = 0; i < sizeof(wrappers) / sizeof(wrappers[0]); ++i) {
        const char *a = name, *b = wrappers[i].Name;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) {
            *wrappers[i].Address = address;
            return wrappers[i].Wrapper;
        }
    }
    return address;
}
#else
const WKPB_ENTRY WkN6SystemWdf[] = {
    WDF_ENTRY(WdfVersionBind),
    WDF_ENTRY(WdfVersionUnbind),
    { "WdfVersionBindClass", (PVOID)&bindWdfClass },
    { "WdfVersionUnbindClass", (PVOID)&unbindWdfClass }
};
#undef WDF_ENTRY

const unsigned long WkN6SystemWdfCount = sizeof(WkN6SystemWdf) / sizeof(WkN6SystemWdf[0]);
#endif
#endif
