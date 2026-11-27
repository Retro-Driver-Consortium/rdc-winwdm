/* PortCls hosted MIDI packet retirement.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>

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

int main(void)
{
    assert(pinLimitStatus(PC_PORT_MIDI) == STATUS_SHARING_VIOLATION);
    assert(pinLimitStatus(PC_PORT_WAVEPCI) == STATUS_UNSUCCESSFUL);
    checkRetire(PC_PORT_MIDI, 0, 1, STATUS_CANCELLED, 1);
    checkRetire(PC_PORT_MIDI, 0, 0, STATUS_CANCELLED, 0);
    checkRetire(PC_PORT_MIDI, 0, 1, STATUS_SUCCESS, 0);
    checkRetire(PC_PORT_MIDI, 1, 1, STATUS_CANCELLED, 0);
    checkRetire(PC_PORT_WAVEPCI, 1, 1, STATUS_CANCELLED, 0);
    puts("PortCls MIDI pin admission and packet retirement passed.");
    return 0;
}
