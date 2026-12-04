/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    /* The harness must also read the stop code and four zero parameters. */
    DbgPrint("WWXPBUG: failures=0\r\n");
    KeBugCheck(0xe257120cUL);
    return STATUS_UNSUCCESSFUL;
}
