/* PortCls stream pin admission and packet retirement.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
static NTSTATUS pinLimitStatus(unsigned kind)
{
    /* A refused MIDI pin create needs error severity. */
    return kind == PC_PORT_MIDI ? STATUS_SHARING_VIOLATION : STATUS_UNSUCCESSFUL;
}

/* Caller holds pin->Lock. */
static void retirePacket(PC_PIN *pin, PC_PACKET *packet, LIST_ENTRY *done, NTSTATUS status)
{
    PC_IRP *info = packet->Irp->Tail.Overlay.DriverContext[0];
    if (pin->Removed) status = STATUS_DEVICE_REMOVED;
    if (info->Capture) {
        packet->Header->DataUsed = pin->Port->Kind == PC_PORT_WAVEPCI ? packet->Done : packet->Offset;
        if (packet->Header->DataUsed > packet->Length) packet->Header->DataUsed = packet->Length;
    }
    /* A canceled MIDI head owns the partial event cursor. The next
     * packet starts at byte zero, including the first write after STOP. */
    if (!NT_SUCCESS(status) && pin->Port->Kind == PC_PORT_MIDI &&
        !pin->Capture && pin->Packets.Flink == &packet->Link) {
        pin->MidiSub = 0;
        pin->MidiTimed = FALSE;
    }
    RemoveEntryList(&packet->Link);
    if (packet->Mdl && !packet->Kept) {
        if (packet->Mapping) MmUnmapLockedPages(packet->Mapping, packet->Mdl);
        MmUnlockPages(packet->Mdl);
        IoFreeMdl(packet->Mdl);
    }
    if (!NT_SUCCESS(status)) info->Status = status;
    if (packet->Kept) CONTAINING_RECORD(packet, PC_KEPT, Packet)->Played = NT_SUCCESS(status);
    if (!--info->Packets) InsertTailList(done, &packet->Irp->Tail.Overlay.ListEntry);
    if (!packet->Kept) WhFree(packet);
}

/* Caller holds pin->Lock. */
static void queuePacket(PC_PIN *pin, PC_PACKET *packet, LIST_ENTRY *done, NTSTATUS status)
{
    InsertTailList(&pin->Packets, &packet->Link);
    pin->Queued += packet->Length;
    if (!packet->Length || !NT_SUCCESS(status) || pin->Removed)
        retirePacket(pin, packet, done, status);
}

/* Caller holds pin->Lock. Packets with live mappings keep their pages. */
static void retireAllPackets(PC_PIN *pin, LIST_ENTRY *done, NTSTATUS status)
{
    LIST_ENTRY *entry = pin->Packets.Flink;
    while (entry != &pin->Packets) {
        PC_PACKET *packet = CONTAINING_RECORD(entry, PC_PACKET, Link);
        PC_IRP *info = packet->Irp->Tail.Overlay.DriverContext[0];
        entry = entry->Flink;
        info->Status = status;
        if (!packet->Mappings) retirePacket(pin, packet, done, status);
    }
}
