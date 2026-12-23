/* The WDM 6.00 names that known drivers and KMDF 1.11 use (record 0192).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_600_USE_H
#define WH_600_USE_H

/* ObDereferenceObject as the hosted driver is given it. */
typedef VOID (NTAPI *WH600_DEREFERENCE)(PVOID object);
VOID Wh600DeferDelete(WH600_DEREFERENCE dereference, PVOID object);

/* Provider handles. A handle is a slot's number and the generation the
 * registration gave it, so EtwWrite can tell a live handle from any other
 * value at every IRQL: chunks are added and never freed, and one aligned
 * 32-bit read decides. The caller serializes Add and Remove. */
#define WH600_ETW_SLOTS 64
#define WH600_ETW_CHUNKS 64
typedef struct { volatile ULONG Generation[WH600_ETW_SLOTS]; } WH600_ETW_CHUNK;
typedef struct {
    WH600_ETW_CHUNK First;
    WH600_ETW_CHUNK *volatile More[WH600_ETW_CHUNKS - 1];
    ULONG LastGeneration;
} WH600_ETW_TABLE;

/* 0 when every slot is taken. *spare, a zeroed chunk or NULL, is set to
 * NULL when the table takes it. */
ULONGLONG Wh600EtwAdd(WH600_ETW_TABLE *table, WH600_ETW_CHUNK **spare);
BOOLEAN Wh600EtwLive(const WH600_ETW_TABLE *table, ULONGLONG handle);
BOOLEAN Wh600EtwRemove(WH600_ETW_TABLE *table, ULONGLONG handle);
NTSTATUS Wh600EtwWriteStatus(const WH600_ETW_TABLE *table, ULONGLONG handle,
    const VOID *event, ULONG count, const VOID *data);

/* The value of a power setting on a system that never sleeps, dims or
 * leaves mains power; NULL when the setting has none here. */
const VOID *Wh600PowerValue(const GUID *setting, PULONG bytes);

/* One service routine on every line interrupt of a device. */
typedef NTSTATUS (NTAPI *WH600_CONNECT_IRQ)(PKINTERRUPT *, PKSERVICE_ROUTINE, PVOID,
    PKSPIN_LOCK, ULONG, KIRQL, KIRQL, KINTERRUPT_MODE, BOOLEAN, KAFFINITY, BOOLEAN);
typedef VOID (NTAPI *WH600_DISCONNECT_IRQ)(PKINTERRUPT);
typedef struct {
    ULONG Vector;
    KIRQL Irql;
    KINTERRUPT_MODE Mode;
    BOOLEAN Share;
    KAFFINITY Mask;
} WH600_LINE;
/* The line interrupt number INDEX, from 0, of a device's translated
 * resources, over all their full descriptors. */
BOOLEAN Wh600NextLine(PCM_RESOURCE_LIST list, ULONG index, WH600_LINE *line);

VOID Wh600LinesInit(VOID);
NTSTATUS Wh600ConnectLines(WH600_CONNECT_IRQ connect, WH600_DISCONNECT_IRQ disconnect,
    PCM_RESOURCE_LIST list, PKINTERRUPT *object, PKSERVICE_ROUTINE routine,
    PVOID context, PKSPIN_LOCK lock, KIRQL synchronize, BOOLEAN floating);
VOID Wh600DisconnectLines(WH600_DISCONNECT_IRQ disconnect, PKINTERRUPT object);

#endif
