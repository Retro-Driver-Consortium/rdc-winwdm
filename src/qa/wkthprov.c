/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* WKTHPROV.SYS reads the native targets for record 0137's residency check
 * without calling them or leaving an image loaded. */
#include <ntddk.h>
#include "wkcc.h"

#define WK_PROV(module, name) extern PVOID _imp__##name;
#include "wkthprov_imports.h"
#undef WK_PROV

static const struct {
    const char *Name;
    const char *Module;
    PVOID *Slot;
} providers[] = {
#define WK_PROV(module, name) { #name, #module, &_imp__##name },
#include "wkthprov_imports.h"
#undef WK_PROV
};

static VOID put(const char *text)
{
    while (*text)
        WkCcOutByte(0xe9, (UCHAR)*text++);
}

static VOID hex(ULONG value, int shift)
{
    static const char digits[] = "0123456789ABCDEF";

    for (; shift >= 0; shift -= 4)
        WkCcOutByte(0xe9, (UCHAR)digits[(value >> shift) & 15]);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG i;

    (void)registry;
    for (i = 0; i < sizeof(providers) / sizeof(providers[0]); ++i) {
        const volatile UCHAR *target = (const volatile UCHAR *)*providers[i].Slot;
        ULONG address = (ULONG)(ULONG_PTR)target;
        ULONG byte;

        put("WKTHWAIT PROV ");
        put(providers[i].Name);
        put(" module=");
        put(providers[i].Module);
        put(" addr=");
        hex(address, 28);
        put(" self=");
        hex((ULONG)(ULONG_PTR)driver->DriverStart, 28);
        put(" bytes=");
        /* Low bindings are recorded without reading from user space. */
        if (address >= 0x80000000UL) {
            for (byte = 0; byte < 64; ++byte)
                hex(target[byte], 4);
        } else {
            put("skip");
        }
        WkCcOutByte(0xe9, '\n');
    }

    put("WKTHWAIT DONE failures=00000000 stranded=00000000\n");
    return STATUS_UNSUCCESSFUL;
}
