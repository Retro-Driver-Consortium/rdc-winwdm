/* The WDM 6.00 names that known drivers and KMDF 1.11 use (record 0192).
 * ABI, IRQL and power setting GUIDs: WDK 7.1 inc/ddk/wdm.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WH_600USE_TEST
#include "../qa/h600use_host.h"
#else
#include "host.h"
#endif
#include "h600use.h"
#include "hreslist.h"

/* ObDereferenceObject may be called at DISPATCH_LEVEL, where an object's
 * delete procedure may not run, so the kernel hands the deletion to a system
 * thread there. Raising first asks for that on every call. */
VOID Wh600DeferDelete(WH600_DEREFERENCE dereference, PVOID object)
{
    KIRQL old = KeGetCurrentIrql();
    BOOLEAN raised = (BOOLEAN)(old < DISPATCH_LEVEL);
    if (raised) KeRaiseIrql(DISPATCH_LEVEL, &old);
    dereference(object);
    if (raised) KeLowerIrql(old);
}

/* -------------------------------------------------------------- providers */

static volatile ULONG *etwSlot(const WH600_ETW_TABLE *table, ULONG index)
{
    const WH600_ETW_CHUNK *chunk;
    if (index >= WH600_ETW_CHUNKS * WH600_ETW_SLOTS) return NULL;
    chunk = index < WH600_ETW_SLOTS ? &table->First : table->More[index / WH600_ETW_SLOTS - 1];
    return chunk ? (volatile ULONG *)&chunk->Generation[index % WH600_ETW_SLOTS] : NULL;
}

ULONGLONG Wh600EtwAdd(WH600_ETW_TABLE *table, WH600_ETW_CHUNK **spare)
{
    volatile ULONG *slot = NULL;
    ULONG index;
    for (index = 0; index < WH600_ETW_CHUNKS * WH600_ETW_SLOTS; ++index) {
        slot = etwSlot(table, index);
        if (!slot) {
            if (!*spare) return 0;
            table->More[index / WH600_ETW_SLOTS - 1] = *spare;
            *spare = NULL;
            slot = etwSlot(table, index);
        }
        if (!*slot) break;
        slot = NULL;
    }
    if (!slot) return 0;
    if (!++table->LastGeneration) ++table->LastGeneration;
    *slot = table->LastGeneration;
    return (ULONGLONG)table->LastGeneration << 32 | (index + 1);
}

static volatile ULONG *etwFind(const WH600_ETW_TABLE *table, ULONGLONG handle)
{
    ULONG generation = (ULONG)(handle >> 32);
    volatile ULONG *slot = generation && (ULONG)handle ? etwSlot(table, (ULONG)handle - 1) : NULL;
    return slot && *slot == generation ? slot : NULL;
}

BOOLEAN Wh600EtwLive(const WH600_ETW_TABLE *table, ULONGLONG handle)
{
    return (BOOLEAN)(etwFind(table, handle) != NULL);
}

BOOLEAN Wh600EtwRemove(WH600_ETW_TABLE *table, ULONGLONG handle)
{
    volatile ULONG *slot = etwFind(table, handle);
    if (!slot) return FALSE;
    *slot = 0;
    return TRUE;
}

/* A handle no registration gave is invalid, and a provider no session
 * enables succeeds with nothing logged. No session exists on these systems.
 * The page's limit of 128 descriptors is not applied: Windows 7 returns
 * success for 129 while the provider is not enabled (record 0192). */
NTSTATUS Wh600EtwWriteStatus(const WH600_ETW_TABLE *table, ULONGLONG handle,
    const VOID *event, ULONG count, const VOID *data)
{
    if (!event || (count && !data)) return STATUS_INVALID_PARAMETER;
    return Wh600EtwLive(table, handle) ? STATUS_SUCCESS : STATUS_INVALID_HANDLE;
}

/* --------------------------------------------------------- power settings */

/* GUID_MIN_POWER_SAVINGS, "almost no power savings measures", is both the
 * personality and the scheme that describes these systems. */
static const GUID minimumSavings =
    { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a,0x85,0xa6,0xe2,0x3a,0x8c,0x63,0x5c } };

const VOID *Wh600PowerValue(const GUID *setting, PULONG bytes)
{
    static const struct { GUID Setting; ULONG Value; } fixed[] = {
        /* GUID_ACDC_POWER_SOURCE: PoAc */
        { { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6,0xbd,0xff,0x34,0xff,0x51,0x65,0x48 } }, 0 },
        /* GUID_VIDEO_, DISK_POWERDOWN_, STANDBY_, HIBERNATE_TIMEOUT: never */
        { { 0x3c0bc021, 0xc8a8, 0x4e07, { 0xa9,0x73,0x6b,0x14,0xcb,0xcb,0x2b,0x7e } }, 0 },
        { { 0x6738e2c4, 0xe8a5, 0x4a42, { 0xb1,0x6a,0xe0,0x40,0xe7,0x69,0x75,0x6e } }, 0 },
        { { 0x29f6c1db, 0x86da, 0x48c5, { 0x9f,0xdb,0xf2,0xb6,0x7b,0x1f,0x44,0xda } }, 0 },
        { { 0x9d7815a6, 0x7ee4, 0x497e, { 0x88,0x88,0x51,0x5a,0x05,0xf0,0x23,0x64 } }, 0 },
        /* GUID_MONITOR_POWER_ON, GUID_CONSOLE_DISPLAY_STATE: on */
        { { 0x02731015, 0x4510, 0x4526, { 0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea } }, 1 },
        { { 0x6fe69556, 0x704a, 0x47a0, { 0x8f,0x24,0xc2,0x8d,0x93,0x6f,0xda,0x47 } }, 1 }
        /* None for the battery, away mode or the lid: Windows 7 makes no
         * first call for them on a machine that has none. */
    };
    static const GUID schemes[] = {
        /* GUID_POWERSCHEME_PERSONALITY, GUID_ACTIVE_POWERSCHEME */
        { 0x245d8541, 0x3943, 0x4422, { 0xb0,0x25,0x13,0xa7,0x84,0xf6,0x79,0xb7 } },
        { 0x31f9f286, 0x5084, 0x42fe, { 0xb7,0x20,0x2b,0x02,0x64,0x99,0x37,0x63 } }
    };
    ULONG i;
    for (i = 0; i < sizeof(fixed) / sizeof(fixed[0]); ++i)
        if (RtlCompareMemory(&fixed[i].Setting, setting, sizeof(GUID)) == sizeof(GUID)) {
            *bytes = sizeof(ULONG);
            return &fixed[i].Value;
        }
    for (i = 0; i < sizeof(schemes) / sizeof(schemes[0]); ++i)
        if (RtlCompareMemory(&schemes[i], setting, sizeof(GUID)) == sizeof(GUID)) {
            *bytes = sizeof(GUID);
            return &minimumSavings;
        }
    return NULL;
}

/* -------------------------------------------------------- line interrupts */

/* The other lines of a device whose driver has one service routine for all.
 * The caller holds one interrupt object, the first, and disconnects them all
 * with it. The lines share one lock and the highest IRQL, so that
 * KeSynchronizeExecution on that object excludes the routine on every line. */
typedef struct {
    LIST_ENTRY Entry;
    KSPIN_LOCK Lock;
    PKINTERRUPT First;
    ULONG Count;
    PKINTERRUPT Other[1];
} WH600_LINES;

static LIST_ENTRY lineSets;
static KSPIN_LOCK lineLock;

VOID Wh600LinesInit(VOID)
{
    InitializeListHead(&lineSets);
    KeInitializeSpinLock(&lineLock);
}

BOOLEAN Wh600NextLine(PCM_RESOURCE_LIST list, ULONG index, WH600_LINE *line)
{
    PCM_FULL_RESOURCE_DESCRIPTOR full = list->List;
    ULONG i, j;
    for (i = 0; i < list->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = full->PartialResourceList.PartialDescriptors;
        for (j = 0; j < full->PartialResourceList.Count; ++j, ++d) {
            if (d->Type != CmResourceTypeInterrupt || index--) continue;
            line->Vector = d->u.Interrupt.Vector;
            line->Irql = (KIRQL)d->u.Interrupt.Level;
            line->Mode = (d->Flags & CM_RESOURCE_INTERRUPT_LATCHED) ? Latched : LevelSensitive;
            line->Share = (BOOLEAN)(d->ShareDisposition == CmResourceShareShared);
            line->Mask = d->u.Interrupt.Affinity;
            return TRUE;
        }
        full = WhAfterFull(full);
    }
    return FALSE;
}

NTSTATUS Wh600ConnectLines(WH600_CONNECT_IRQ connect, WH600_DISCONNECT_IRQ disconnect,
    PCM_RESOURCE_LIST list, PKINTERRUPT *object, PKSERVICE_ROUTINE routine,
    PVOID context, PKSPIN_LOCK lock, KIRQL synchronize, BOOLEAN floating)
{
    WH600_LINES *set = NULL;
    WH600_LINE line;
    PKINTERRUPT made;
    ULONG count, i;
    KIRQL old;
    NTSTATUS status = STATUS_SUCCESS;

    *object = NULL;
    for (count = 0; Wh600NextLine(list, count, &line); ++count)
        if (line.Irql > synchronize) synchronize = line.Irql;
    if (!count) return STATUS_NOT_FOUND;
    if (count > 1) {
        set = WhAlloc(NonPagedPool, sizeof(*set) + (count - 2) * sizeof(set->Other[0]));
        if (!set) return STATUS_INSUFFICIENT_RESOURCES;
        KeInitializeSpinLock(&set->Lock);
        set->Count = 0;
        if (!lock) lock = &set->Lock;
    }
    for (i = 0; i < count; ++i) {
        Wh600NextLine(list, i, &line);
        made = NULL;
        status = connect(i ? &made : object, routine, context, lock, line.Vector, line.Irql,
                         synchronize, line.Mode, line.Share, line.Mask, floating);
        if (!NT_SUCCESS(status)) break;
        if (i) set->Other[set->Count++] = made;
    }
    if (!NT_SUCCESS(status)) {
        while (set && set->Count) disconnect(set->Other[--set->Count]);
        if (i) disconnect(*object);
        *object = NULL;
        if (set) WhFree(set);
        return status;
    }
    if (!set) return status;
    set->First = *object;
    KeAcquireSpinLock(&lineLock, &old);
    InsertTailList(&lineSets, &set->Entry);
    KeReleaseSpinLock(&lineLock, old);
    return status;
}

VOID Wh600DisconnectLines(WH600_DISCONNECT_IRQ disconnect, PKINTERRUPT object)
{
    WH600_LINES *set = NULL;
    PLIST_ENTRY entry;
    KIRQL old;
    KeAcquireSpinLock(&lineLock, &old);
    for (entry = lineSets.Flink; entry != &lineSets; entry = entry->Flink) {
        WH600_LINES *candidate = CONTAINING_RECORD(entry, WH600_LINES, Entry);
        if (candidate->First != object) continue;
        RemoveEntryList(entry);
        set = candidate;
        break;
    }
    KeReleaseSpinLock(&lineLock, old);
    if (set) while (set->Count) disconnect(set->Other[--set->Count]);
    disconnect(object);
    /* The lines may use the set's own lock until the last is gone. */
    if (set) WhFree(set);
}
