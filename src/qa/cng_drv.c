/* WKCNGT.SYS: the BCrypt contract read in a guest (design record 0116,
 * section 6). A driver with no device that imports the twelve names from
 * cng.sys, so that WDMHOST.SYS and WINWDM.386 give it RDCCNG.SYS and Windows
 * 7 its own cng.sys, and runs cng_contract.c from DriverEntry. Each line goes
 * to QEMU's debug console (port 0xE9) as "WKCNGT: <text>", the same way on
 * every system; the closing line also goes through DbgPrint, as "wkcngt".
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"
#include "../kernel/wkddk.h"
#include "../kernel/wkcng.h"
#include "cng_contract.h"

static KIRQL before;

static VOID put(const char *s)
{
    while (*s) WkCcOutByte(0xe9, (unsigned char)*s++);
}

VOID CngSay(const char *text)
{
    put("WKCNGT: ");
    put(text);
    put("\r\n");
}

VOID CngRaise(VOID) { KeRaiseIrql(DISPATCH_LEVEL, &before); }
VOID CngLower(VOID) { KeLowerIrql(before); }

static VOID NTAPI unload(PDRIVER_OBJECT driver) { (void)driver; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    ULONG failed;
    (void)path;
    driver->DriverUnload = unload;
    CngSay("start");
    failed = CngContract();
    DbgPrint("wkcngt: %u failed\n", failed);
    return STATUS_SUCCESS;
}
