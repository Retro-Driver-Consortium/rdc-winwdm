/* WKN6.SYS's own answers for Windows 7's four usbd.sys names (design record
 * 0089, section 3b): the loader (wkn6load.c) binds a vendor image's usbd.sys
 * import to the running system's USBD.SYS first and asks here only for a name
 * that file does not export. Windows 2000, XP and Server 2003 export
 * USBD_QueryBusTime and USBD_GetPdoRegistryParameter but not
 * USBD_ValidateConfigurationDescriptor or USBD_GetRegistryKeyValue
 * (scripts/imports/systems, usbd.exp), so in practice those two are answered
 * here. The routines are kernel/usbd_w7.c's, as Windows 7's usbd.sys answers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <ntddk.h>
#include "../kernel/usbd_w7.h"

PVOID WkN6UsbdOwn(const char *name);

typedef struct WKN6_USBD_OWN {
    const char *Name;
    PVOID Routine;
} WKN6_USBD_OWN;

static int wkn6UsbdSame(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

/* The routine of one of the four names, by its undecorated name as the kit
 * libraries import it; NULL for any other name. IRQL: PASSIVE_LEVEL; no lock
 * held. */
PVOID WkN6UsbdOwn(const char *name)
{
    static const WKN6_USBD_OWN own[] = {
        { "USBD_ValidateConfigurationDescriptor", (PVOID)WkUsbdValidateConfigurationDescriptor },
        { "USBD_GetRegistryKeyValue", (PVOID)WkUsbdGetRegistryKeyValue },
        { "USBD_GetPdoRegistryParameter", (PVOID)WkUsbdGetPdoRegistryParameter },
        { "USBD_QueryBusTime", (PVOID)WkUsbdQueryBusTime },
    };
    unsigned i;

    if (!name) return NULL;
    for (i = 0; i < sizeof(own) / sizeof(own[0]); ++i)
        if (wkn6UsbdSame(own[i].Name, name)) return own[i].Routine;
    return NULL;
}
