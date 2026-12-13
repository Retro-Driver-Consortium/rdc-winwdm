/* The exported forms of the Windows 7 kernel names of record 0086, amendment
 * 8: the secure run-time routines (wdmcrts.h) and the performance counter
 * library (wdmpcw.h), for WhWdm600Exports (WDMHOST.SYS) and Wk600Exports.
 * The includer has <ntddk.h> (or its host model) and defines the WK_PCW_*
 * primitives of wdmpcw.h first; each table names the ten rows itself.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDM7RT_H
#define WK_WDM7RT_H

#include "wdmcrts.h"
#include "wdmpcw.h"

/* WDK 7.1 inc/crt: the run-time routines are cdecl (__ALTDECL), whatever the
 * image's default convention; the Pcw routines are NTAPI (wdm.h). */
static int WK_CDECL w7MemcpyS(void *destination, size_t size, const void *source, size_t count)
{
    return wkCrtMemcpyS(destination, size, source, count);
}

static int WK_CDECL w7StrcpyS(char *destination, size_t size, const char *source)
{
    return wkCrtStrcpyS(destination, size, source);
}

static int WK_CDECL w7StrcatS(char *destination, size_t size, const char *source)
{
    return wkCrtStrcatS(destination, size, source);
}

static int WK_CDECL w7StrncpyS(char *destination, size_t size, const char *source, size_t count)
{
    return wkCrtStrncpyS(destination, size, source, count);
}

static size_t WK_CDECL w7Strnlen(const char *text, size_t maximum)
{
    return wkCrtStrnlen(text, maximum);
}

static int WK_CDECL w7SprintfS(char *buffer, size_t size, const char *format, ...)
{
    va_list args;
    int result;
    va_start(args, format);
    result = wkCrtVsprintfS(buffer, size, format, args);
    va_end(args);
    return result;
}

static NTSTATUS NTAPI w7PcwRegister(PVOID *registration, PVOID info)
{
    return (NTSTATUS)wkPcwRegister(registration, (const WK_PCW_INFO *)info);
}

static VOID NTAPI w7PcwUnregister(PVOID registration)
{
    wkPcwUnregister(registration);
}

static NTSTATUS NTAPI w7PcwCreateInstance(PVOID *instance, PVOID registration, PVOID name,
    ULONG count, PVOID data)
{
    return (NTSTATUS)wkPcwCreateInstance(instance, registration, (const WK_PCW_STRING *)name,
        count, (const WK_PCW_DATA *)data);
}

static VOID NTAPI w7PcwCloseInstance(PVOID instance)
{
    wkPcwCloseInstance(instance);
}

#endif
