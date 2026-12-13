/* The WDM 6.00 supplement as the second source of WKN6.SYS's kernel
 * resolver on Windows XP and Server 2003, x86 and x64 (design record 0121,
 * section 4; the supplement is records 0083 and 0088's, w120/wk600nt.c).
 * The loader asks the system's MmGetSystemRoutineAddress first, so a native
 * export always wins; this file answers only a kernel name the system lacks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wdm600.h"

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name));
BOOLEAN Wk600NtReady(VOID);
PVOID Wk600NtLookupSupplement(const char *name);
PVOID WkN6W600Lookup(const char *name);
VOID WkN6W600Release(void);

/* 0 not set up, 1 ready, 2 the system lacks a primitive the supplement needs. */
static int supplementState;

static PVOID NTAPI systemAddress(const char *name)
{
    WCHAR wide[128];
    UNICODE_STRING u;
    unsigned i;

    for (i = 0; name[i]; ++i) {
        if (i == 127) return NULL;
        wide[i] = (WCHAR)(unsigned char)name[i];
    }
    wide[i] = 0;
    RtlInitUnicodeString(&u, wide);
    return MmGetSystemRoutineAddress(&u);
}

static int sameName(const char *a, const char *b)
{
    for (; *a && *a == *b; ++a, ++b) {
    }
    return *a == *b;
}

/* Binding runs in the loader's DriverEntry at PASSIVE_LEVEL, one image at a
 * time, so the first ask sets the supplement's cache up without a lock. */
PVOID WkN6W600Lookup(const char *name)
{
    const WK_RTL_EXPORT *entry;
    PVOID address;

    if (!name) return NULL;
    if (!supplementState) {
        if (KeGetCurrentIrql() != PASSIVE_LEVEL) return NULL;
        Wk600NtSetLookup(systemAddress);
        if (Wk600NtReady()) {
            supplementState = 1;
        } else {
            Wk600NtSetLookup(NULL);
            supplementState = 2;
        }
    }
    if (supplementState != 1) return NULL;
    address = Wk600NtLookupSupplement(name);
    if (address) return address;
    for (entry = Wk600Exports; entry->Name; ++entry)
        if (sameName(entry->Name, name)) return entry->Address;
    return NULL;
}

/* Called by the loader's clean stop, once no code of the vendor image can run. */
VOID WkN6W600Release(void)
{
    if (supplementState == 1) Wk600NtSetLookup(NULL);
    supplementState = 0;
}
