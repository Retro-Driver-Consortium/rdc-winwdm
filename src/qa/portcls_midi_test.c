/* PortCls hosted MIDI packet retirement.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <stddef.h>

#define CONTAINING_RECORD(ptr, type, field) ((type *)((char *)(ptr) - offsetof(type, field)))

typedef struct List { struct List *Flink, *Blink; } LIST_ENTRY;
typedef int NTSTATUS;
#define FALSE 0
#define NT_SUCCESS(status) ((status) >= 0)
enum { PC_PORT_MIDI, PC_PORT_WAVEPCI };
#define STATUS_SHARING_VIOLATION ((NTSTATUS)0xc0000043UL)
enum { STATUS_SUCCESS, STATUS_UNSUCCESSFUL = -2, STATUS_CANCELLED = -3 };

typedef struct {
    struct { struct { void *DriverContext[1]; LIST_ENTRY ListEntry; } Overlay; } Tail;
} IRP;
typedef struct { int Capture, Packets; NTSTATUS Status; } PC_IRP;
typedef struct { unsigned DataUsed; } Header;
typedef struct {
    LIST_ENTRY Link;
    void *Mdl, *System;
    IRP *Irp;
    Header *Header;
    unsigned Offset, Done, Length;
} PC_PACKET;
typedef struct { unsigned Kind; } Port;
typedef struct {
    Port *Port;
    LIST_ENTRY Packets;
    unsigned MidiSub;
    int Capture, MidiTimed;
} PC_PIN;

static void RemoveEntryList(LIST_ENTRY *entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
}

static void InsertTailList(LIST_ENTRY *head, LIST_ENTRY *entry)
{
    entry->Flink = head;
    entry->Blink = head->Blink;
    head->Blink->Flink = entry;
    head->Blink = entry;
}

static void MmUnmapLockedPages(void *system, void *mdl) { (void)system; (void)mdl; }
static void MmUnlockPages(void *mdl) { (void)mdl; }
static void IoFreeMdl(void *mdl) { (void)mdl; }
static void WhFree(void *packet) { (void)packet; }

#include "../host/pcpacket.h"

static void checkRetire(unsigned kind, int capture, int head, NTSTATUS status, int reset)
{
    Port port = {kind};
    PC_PIN pin = {0};
    LIST_ENTRY done = {&done, &done};
    Header header = {0};
    PC_IRP info = {capture, 1, STATUS_SUCCESS};
    IRP irp = {0};
    PC_PACKET current = {0}, other = {0};
    pin.Port = &port;
    pin.Packets.Flink = pin.Packets.Blink = &pin.Packets;
    pin.Capture = capture;
    pin.MidiSub = 3;
    pin.MidiTimed = 1;
    irp.Tail.Overlay.DriverContext[0] = &info;
    current.Irp = &irp;
    current.Header = &header;
    current.Length = 8;
    current.Offset = 5;
    current.Done = 4;
    if (!head) InsertTailList(&pin.Packets, &other.Link);
    InsertTailList(&pin.Packets, &current.Link);
    if (head) InsertTailList(&pin.Packets, &other.Link);
    retirePacket(&pin, &current, &done, status);
    assert(pin.Packets.Flink == &other.Link);
    assert(done.Flink == &irp.Tail.Overlay.ListEntry && info.Packets == 0 && info.Status == status);
    assert(pin.MidiSub == (reset ? 0u : 3u) && pin.MidiTimed == !reset);
    assert(header.DataUsed == (capture ? (kind == PC_PORT_WAVEPCI ? 4u : 5u) : 0u));
}

typedef long LONG;
typedef void VOID, *PVOID;
#define NTAPI
#include "../kernel/wkcc.h"

typedef struct Dpc {
    void (*Run)(struct Dpc *, PVOID, PVOID, PVOID);
    int Queued;
} KDPC, *PKDPC;

typedef struct {
    KDPC Dpc;
    volatile LONG ServiceState;
    unsigned References, Queues, Passes, Retirements;
    int UpdateActive;
    PC_PIN Pin;
    LIST_ENTRY Done;
} PC_GROUP, *PSERVICEGROUP;

static void groupAddRef(PSERVICEGROUP group)
{
    assert(group->References);
    ++group->References;
}

static void groupRelease(PSERVICEGROUP group)
{
    assert(group->References && (group->References > 1 || !group->Dpc.Queued));
    --group->References;
}

static void KeInsertQueueDpc(PKDPC dpc, PVOID a, PVOID b)
{
    PC_GROUP *group = CONTAINING_RECORD(dpc, PC_GROUP, Dpc);
    assert(!dpc->Queued && group->References && !a && !b);
    dpc->Queued = 1;
    ++group->Queues;
}

static void groupServiceMembers(PC_GROUP *group);
#include "../host/pcservice.h"

static void fakeMidiUpdate(PC_GROUP *group)
{
    PC_PIN *pin = &group->Pin;
    PC_PACKET *packet;
    assert(!group->UpdateActive);
    if (pin->Packets.Flink == &pin->Packets) return;

    group->UpdateActive = 1;
    packet = CONTAINING_RECORD(pin->Packets.Flink, PC_PACKET, Link);
    /* The miniport's Write notifies before the outer update uses packet again. */
    groupRequestService(group);
    groupRequestService(group);
    assert(pin->Packets.Flink == &packet->Link && !group->Retirements);
    retirePacket(pin, packet, &group->Done, STATUS_SUCCESS);
    ++group->Retirements;
    group->UpdateActive = 0;
}

static void groupServiceMembers(PC_GROUP *group)
{
    ++group->Passes;
    fakeMidiUpdate(group);
}

static void dispatchDpc(PC_GROUP *group)
{
    assert(group->Dpc.Queued && !group->UpdateActive);
    group->Dpc.Queued = 0;
    group->Dpc.Run(&group->Dpc, group, NULL, NULL);
}

static void checkWriteNotification(int direct)
{
    PC_GROUP group = {0};
    Port port = {PC_PORT_MIDI};
    PC_IRP info = {0, 1, STATUS_SUCCESS};
    IRP irp = {0};
    PC_PACKET packet = {0};
    unsigned expected = direct ? 1 : 2;
    group.Dpc.Run = groupDpc;
    group.References = 1;
    group.Pin.Port = &port;
    group.Pin.Packets.Flink = group.Pin.Packets.Blink = &group.Pin.Packets;
    group.Done.Flink = group.Done.Blink = &group.Done;
    irp.Tail.Overlay.DriverContext[0] = &info;
    packet.Irp = &irp;
    InsertTailList(&group.Pin.Packets, &packet.Link);

    if (direct) fakeMidiUpdate(&group);
    else {
        groupRequestService(&group);
        groupRequestService(&group);
    }
    assert(!group.Passes && group.Queues == 1 && group.References == 2);
    dispatchDpc(&group);
    assert(group.Passes == 1 && group.Queues == expected);
    assert(group.Retirements == 1 && info.Packets == 0);
    assert(group.Done.Flink == &irp.Tail.Overlay.ListEntry);
    /* The queued follow-up owns the group even after its caller releases it. */
    groupRelease(&group);
    if (!direct) dispatchDpc(&group);
    assert(group.Passes == expected && group.Retirements == 1);
    assert(!group.Dpc.Queued && !group.References && group.ServiceState == PC_SERVICE_IDLE);
}

int main(void)
{
    assert(pinLimitStatus(PC_PORT_MIDI) == STATUS_SHARING_VIOLATION);
    assert(pinLimitStatus(PC_PORT_WAVEPCI) == STATUS_UNSUCCESSFUL);
    checkRetire(PC_PORT_MIDI, 0, 1, STATUS_CANCELLED, 1);
    checkRetire(PC_PORT_MIDI, 0, 0, STATUS_CANCELLED, 0);
    checkRetire(PC_PORT_MIDI, 0, 1, STATUS_SUCCESS, 0);
    checkRetire(PC_PORT_MIDI, 1, 1, STATUS_CANCELLED, 0);
    checkRetire(PC_PORT_WAVEPCI, 1, 1, STATUS_CANCELLED, 0);
    checkWriteNotification(1);
    checkWriteNotification(0);
    puts("PortCls MIDI: 9 cases passed (2 admission, 5 retirement, 2 notification).");
    return 0;
}
