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
#define STATUS_DEVICE_REMOVED ((NTSTATUS)0xc00002b6UL)
enum { STATUS_SUCCESS, STATUS_UNSUCCESSFUL = -2, STATUS_CANCELLED = -3 };

typedef struct {
    struct { struct { void *DriverContext[1]; LIST_ENTRY ListEntry; } Overlay; } Tail;
} IRP;
typedef struct { int Capture, Packets; NTSTATUS Status; } PC_IRP;
typedef struct { unsigned DataUsed; } Header;
typedef struct {
    LIST_ENTRY Link;
    void *Mdl, *System, *Mapping;
    IRP *Irp;
    Header *Header;
    unsigned Offset, Done, Length, Mappings;
    int Kept;                   /* never set here: a mixer's own packet */
} PC_PACKET;
typedef struct { PC_PACKET Packet; int Played; } PC_KEPT;
typedef struct { unsigned Kind; } Port;
typedef struct {
    Port *Port;
    LIST_ENTRY Packets;
    unsigned MidiSub, Queued, MapCount;
    int Capture, MidiTimed, Removed;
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

static int IsListEmpty(const LIST_ENTRY *head) { return head->Flink == head; }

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

static void checkRemoval(unsigned kind, int capture, int removedBeforeQueue)
{
    Port port = {kind};
    PC_PIN pin = {0};
    LIST_ENTRY done = {&done, &done};
    Header headers[2] = {{0}, {0}};
    PC_IRP info = {capture, 2, STATUS_SUCCESS};
    IRP irp = {0};
    PC_PACKET packets[2] = {0};
    unsigned i;

    pin.Port = &port;
    pin.Packets.Flink = pin.Packets.Blink = &pin.Packets;
    pin.Capture = capture;
    pin.MidiSub = 3;
    pin.MidiTimed = 1;
    pin.Removed = removedBeforeQueue;
    irp.Tail.Overlay.DriverContext[0] = &info;
    for (i = 0; i < 2; ++i) {
        packets[i].Irp = &irp;
        packets[i].Header = &headers[i];
        packets[i].Length = 8;
        packets[i].Offset = i ? 0 : 5;
        packets[i].Done = i ? 0 : 4;
        queuePacket(&pin, &packets[i], &done, STATUS_SUCCESS);
        if (!removedBeforeQueue || !i) assert(IsListEmpty(&done));
    }
    if (!removedBeforeQueue) {
        assert(info.Packets == 2 && !IsListEmpty(&pin.Packets));
        pin.Removed = 1;
        retireAllPackets(&pin, &done, STATUS_DEVICE_REMOVED);
    }
    assert(IsListEmpty(&pin.Packets) && info.Packets == 0);
    assert(info.Status == STATUS_DEVICE_REMOVED);
    assert(done.Flink == &irp.Tail.Overlay.ListEntry && done.Blink == done.Flink);
    assert(headers[0].DataUsed == (capture ? (kind == PC_PORT_WAVEPCI ? 4u : 5u) : 0u));
    assert(!headers[1].DataUsed);
    if (!capture) assert(!pin.MidiSub && !pin.MidiTimed);
    RemoveEntryList(done.Flink);
    retireAllPackets(&pin, &done, STATUS_DEVICE_REMOVED);
    assert(IsListEmpty(&done));
}

typedef long LONG;
typedef void VOID, *PVOID;
typedef long long LONGLONG;
typedef struct { LONGLONG QuadPart; } LARGE_INTEGER;
#define NTAPI
#include "../kernel/wkcc.h"

typedef struct Dpc {
    void (*Run)(struct Dpc *, PVOID, PVOID, PVOID);
    int Queued;
} KDPC, *PKDPC;

typedef struct { PKDPC Dpc; } KTIMER;

typedef struct {
    KDPC Dpc, RetryDpc;
    KTIMER RetryTimer;
    volatile LONG ServiceState;
    unsigned References, Queues, Passes, Retirements;
    int UpdateActive, Busy, Destroyed;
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
    assert(group->References && !group->Destroyed);
    if (!--group->References) {
        assert(!group->Dpc.Queued && !group->RetryDpc.Queued && !group->RetryTimer.Dpc);
        assert(!group->UpdateActive);
        group->Destroyed = 1;
    }
}

static void KeInsertQueueDpc(PKDPC dpc, PVOID a, PVOID b)
{
    PC_GROUP *group = CONTAINING_RECORD(dpc, PC_GROUP, Dpc);
    assert(!dpc->Queued && group->References && !a && !b);
    dpc->Queued = 1;
    ++group->Queues;
}

static unsigned KeQueryTimeIncrement(void) { return 156250; }

static void KeSetTimer(KTIMER *timer, LARGE_INTEGER due, PKDPC dpc)
{
    PC_GROUP *group = CONTAINING_RECORD(timer, PC_GROUP, RetryTimer);
    assert(!timer->Dpc && dpc == &group->RetryDpc && !dpc->Queued);
    assert(group->References && !group->Destroyed && due.QuadPart == -256250);
    timer->Dpc = dpc;
}

static void groupServiceMembers(PC_GROUP *group);
#define WhInterlockedCompareExchange WK_CMPXCHG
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
    if (!group->Busy) {
        retirePacket(pin, packet, &group->Done, STATUS_SUCCESS);
        ++group->Retirements;
    }
    group->UpdateActive = 0;
}

static void groupServiceMembers(PC_GROUP *group)
{
    assert(group->References && !group->Destroyed);
    ++group->Passes;
    fakeMidiUpdate(group);
}

static void dispatchDpc(PC_GROUP *group, PKDPC dpc)
{
    assert(dpc->Queued && !group->UpdateActive && !group->Destroyed);
    dpc->Queued = 0;
    dpc->Run(dpc, group, NULL, NULL);
}

static void expireRetry(PC_GROUP *group)
{
    PKDPC dpc = group->RetryTimer.Dpc;
    assert(dpc && !dpc->Queued && !group->Dpc.Queued);
    group->RetryTimer.Dpc = NULL;
    dpc->Queued = 1;
    dispatchDpc(group, dpc);
}

static void initGroup(PC_GROUP *group)
{
    group->Dpc.Run = group->RetryDpc.Run = groupDpc;
    group->References = 1;
    group->Pin.Packets.Flink = group->Pin.Packets.Blink = &group->Pin.Packets;
    group->Done.Flink = group->Done.Blink = &group->Done;
}

static void checkWriteNotification(int direct, int busy)
{
    PC_GROUP group = {0};
    Port port = {PC_PORT_MIDI};
    PC_IRP info = {0, 1, STATUS_SUCCESS};
    IRP irp = {0};
    PC_PACKET packet = {0};
    unsigned expected = busy ? 6 : (direct ? 1 : 2);
    unsigned i;
    initGroup(&group);
    group.Busy = busy;
    group.Pin.Port = &port;
    irp.Tail.Overlay.DriverContext[0] = &info;
    packet.Irp = &irp;
    InsertTailList(&group.Pin.Packets, &packet.Link);

    if (direct) fakeMidiUpdate(&group);
    else {
        groupRequestService(&group);
        groupRequestService(&group);
    }
    assert(!group.Passes && group.Queues == 1 && group.References == 2);
    groupRelease(&group);
    dispatchDpc(&group, &group.Dpc);
    if (busy) {
        for (i = 1; i <= 3; ++i) {
            assert(group.Passes == i && !group.Dpc.Queued && !group.RetryDpc.Queued);
            assert(group.Queues == 1 && group.References == 1 && !group.Destroyed);
            assert(group.ServiceState == PC_SERVICE_QUEUED);
            assert(info.Packets == 1 && group.Pin.Packets.Flink == &packet.Link);
            expireRetry(&group);
        }
        group.Busy = 0;
    }
    if (!direct) {
        assert(group.References == 1 && group.ServiceState == PC_SERVICE_QUEUED);
        assert(!group.Dpc.Queued && !group.RetryDpc.Queued);
        expireRetry(&group);
    }
    if (busy) {
        assert(group.Retirements == 1 && group.References == 1);
        expireRetry(&group);
    }
    assert(group.Passes == expected && group.Queues == 1 && group.Retirements == 1);
    assert(info.Packets == 0 && group.Done.Flink == &irp.Tail.Overlay.ListEntry);
    assert(!group.References && group.Destroyed && group.ServiceState == PC_SERVICE_IDLE);
}

static void checkImmediateNotification(void)
{
    PC_GROUP group = {0};
    initGroup(&group);
    groupRequestService(&group);
    assert(group.Queues == 1 && !group.Passes && group.References == 2);
    dispatchDpc(&group, &group.Dpc);
    assert(group.Passes == 1 && group.References == 1 && !group.Destroyed);
    groupRelease(&group);
    assert(group.Destroyed);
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
    checkRemoval(PC_PORT_MIDI, 0, 0);
    checkRemoval(PC_PORT_MIDI, 1, 0);
    checkRemoval(PC_PORT_MIDI, 0, 1);
    checkRemoval(PC_PORT_WAVEPCI, 1, 0);
    checkWriteNotification(1, 0);
    checkWriteNotification(0, 0);
    checkWriteNotification(0, 1);
    checkImmediateNotification();
    puts("PortCls MIDI: 15 cases passed (2 admission, 5 retirement, 4 removal, 4 notification).");
    return 0;
}
