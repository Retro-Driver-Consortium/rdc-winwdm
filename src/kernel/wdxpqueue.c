/* 98-family controlled StartIo bindings over the supplement's queue.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* The controlled 9x loader routes the family before DriverEntry. Native
 * cancellation uses the same IRP fields and system cancel spin lock as
 * devqueue.c. There is no private fallback for an unowned device queue. */
static VOID NTAPI W120_9xStartPacket(PDEVICE_OBJECT device, PIRP irp, PULONG key, PDRIVER_CANCEL cancel)
{
    if (dqExtra(device)) ioStartPacket(device, irp, key, cancel);
    else dqNoRecord();
}
static VOID NTAPI W120_9xStartNext(PDEVICE_OBJECT device, BOOLEAN cancel)
{
    if (dqExtra(device)) ioStartNextPacket(device, cancel);
    else dqNoRecord();
}
static VOID NTAPI W120_9xStartNextKey(PDEVICE_OBJECT device, BOOLEAN cancel, ULONG key)
{
    if (dqExtra(device)) ioStartNextPacketByKey(device, cancel, key);
    else dqNoRecord();
}

static BOOLEAN NTAPI W120_9xCancelIrp(PIRP irp) { return IoCancelIrp(irp); }

PVOID WkW120PrivateIo(const char *name)
{
    static const WK_RTL_EXPORT family[] = {
        { "IoAllocateErrorLogEntry", (PVOID)W120_IoAllocateErrorLogEntry },
        { "IoWriteErrorLogEntry", (PVOID)W120_IoWriteErrorLogEntry },
        { "IoFreeErrorLogEntry", (PVOID)W120_IoFreeErrorLogEntry },
        { "IoCreateDevice", (PVOID)W120_IoCreateDevice },
        { "IoDeleteDevice", (PVOID)W120_IoDeleteDevice },
        { "IoStartPacket", (PVOID)W120_9xStartPacket },
        { "IoStartNextPacket", (PVOID)W120_9xStartNext },
        { "IoStartNextPacketByKey", (PVOID)W120_9xStartNextKey },
        { "IoSetStartIoAttributes", (PVOID)ioSetStartIoAttributes },
        { "IoCancelIrp", (PVOID)W120_9xCancelIrp },
        { NULL, NULL }
    };
    const WK_RTL_EXPORT *e;
    if (WkW120UsesNtTypeImports() || !WkW120OptedIn()) return NULL;
    for (e = family; e->Name; ++e)
        if (WkW120StrEq(e->Name, name)) return e->Address;
    return NULL;
}
