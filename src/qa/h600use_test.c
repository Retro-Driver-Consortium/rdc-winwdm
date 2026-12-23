/* Host test of the WDM 6.00 names of record 0192: the deferred dereference,
 * provider handles, power setting values, line interrupts, the NTDDI rules
 * and the fallback random sequence.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "h600use_host.h"
#include "../host/h600use.h"
#include "../host/h600pure.h"

#define CHECK(test) do { \
    ++checks; \
    if (!(test)) { printf("FAIL %s\n", #test); exit(1); } \
} while (0)

static unsigned checks;
static KIRQL irql;
static unsigned raises, lowers, pool, poolLeft = 1000;
static KSPIN_LOCK *locked;
static SIZE_T lastBytes;
static int liveIn(const VOID *block);

KIRQL KeGetCurrentIrql(void) { return irql; }
KIRQL FASTCALL KfRaiseIrql(KIRQL to)
{
    KIRQL old = irql;
    CHECK(to >= irql);
    irql = to;
    ++raises;
    return old;
}
VOID FASTCALL KfLowerIrql(KIRQL to)
{
    CHECK(to <= irql);
    irql = to;
    ++lowers;
}
KIRQL FASTCALL KfAcquireSpinLock(PKSPIN_LOCK lock)
{
    KIRQL old = irql;
    CHECK(!locked && irql <= DISPATCH_LEVEL);
    locked = lock;
    irql = DISPATCH_LEVEL;
    return old;
}
VOID FASTCALL KfReleaseSpinLock(PKSPIN_LOCK lock, KIRQL old)
{
    CHECK(locked == lock);
    locked = NULL;
    irql = old;
}
SIZE_T NTAPI RtlCompareMemory(const VOID *left, const VOID *right, SIZE_T bytes)
{
    return memcmp(left, right, bytes) ? 0 : bytes;
}
PVOID WhAlloc(POOL_TYPE type, SIZE_T bytes)
{
    CHECK(type == NonPagedPool && !locked);
    lastBytes = bytes;
    if (!poolLeft) return NULL;
    --poolLeft;
    ++pool;
    return memset(malloc(bytes), 0xa5, bytes);
}
VOID WhFree(PVOID block)
{
    CHECK(block && !locked && !liveIn(block));
    --pool;
    free(block);
}

/* -------------------------------------------------------------- dereference */

static PVOID dropped;
static KIRQL droppedAt;
static VOID NTAPI dereference(PVOID object) { dropped = object; droppedAt = irql; }

static void deferred(void)
{
    static const KIRQL levels[] = { PASSIVE_LEVEL, APC_LEVEL, DISPATCH_LEVEL };
    unsigned i;
    int object;
    for (i = 0; i < 3; ++i) {
        irql = levels[i];
        dropped = NULL;
        raises = lowers = 0;
        Wh600DeferDelete(dereference, &object);
        CHECK(dropped == &object && droppedAt == DISPATCH_LEVEL);
        CHECK(irql == levels[i]);
        CHECK(raises == lowers && raises == (levels[i] < DISPATCH_LEVEL));
    }
    irql = PASSIVE_LEVEL;
}

/* ---------------------------------------------------------------- providers */

static void providers(void)
{
    enum { ALL = WH600_ETW_SLOTS * WH600_ETW_CHUNKS };
    static WH600_ETW_TABLE table;
    static ULONGLONG handles[ALL];
    static unsigned char data[1];
    WH600_ETW_CHUNK *spare = NULL;
    ULONGLONG again;
    unsigned i, chunks = 0;
    for (i = 0; i < ALL; ++i) {
        handles[i] = Wh600EtwAdd(&table, &spare);
        if (!handles[i]) {
            CHECK(i && i % WH600_ETW_SLOTS == 0);
            spare = calloc(1, sizeof(*spare));
            ++chunks;
            handles[i] = Wh600EtwAdd(&table, &spare);
            CHECK(!spare);
        }
        CHECK(handles[i] && Wh600EtwLive(&table, handles[i]));
        CHECK(!i || handles[i] != handles[i - 1]);
    }
    CHECK(chunks == WH600_ETW_CHUNKS - 1);
    spare = calloc(1, sizeof(*spare));
    CHECK(!Wh600EtwAdd(&table, &spare) && spare);
    free(spare);
    spare = NULL;
    CHECK(Wh600EtwRemove(&table, handles[100]) && !Wh600EtwLive(&table, handles[100]));
    CHECK(!Wh600EtwRemove(&table, handles[100]));
    again = Wh600EtwAdd(&table, &spare);
    /* The slot is used again and the old handle stays dead. */
    CHECK((ULONG)again == (ULONG)handles[100] && again != handles[100]);
    CHECK(Wh600EtwLive(&table, again) && !Wh600EtwLive(&table, handles[100]));
    CHECK(!Wh600EtwLive(&table, 0) && !Wh600EtwLive(&table, (ULONG)again));
    CHECK(!Wh600EtwLive(&table, again & ~(ULONGLONG)0xffffffff));
    CHECK(!Wh600EtwLive(&table, (again & ~(ULONGLONG)0xffffffff) | (ALL + 1)));
    CHECK(!Wh600EtwLive(&table, ~(ULONGLONG)0));

    CHECK(Wh600EtwWriteStatus(&table, again, data, 0, NULL) == STATUS_SUCCESS);
    CHECK(Wh600EtwWriteStatus(&table, again, data, 128, data) == STATUS_SUCCESS);
    CHECK(Wh600EtwWriteStatus(&table, again, data, 129, data) == STATUS_SUCCESS);
    CHECK(Wh600EtwWriteStatus(&table, again, data, 1, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600EtwWriteStatus(&table, again, NULL, 0, NULL) == STATUS_INVALID_PARAMETER);
    CHECK(Wh600EtwWriteStatus(&table, handles[100], data, 0, NULL) == STATUS_INVALID_HANDLE);
    CHECK(Wh600EtwWriteStatus(&table, 0, data, 0, NULL) == STATUS_INVALID_HANDLE);

    /* The generation skips zero, which marks a free slot. */
    CHECK(Wh600EtwRemove(&table, again));
    table.LastGeneration = 0xffffffffu;
    again = Wh600EtwAdd(&table, &spare);
    CHECK(again >> 32 == 1 && Wh600EtwLive(&table, again));
    for (i = 0; i < WH600_ETW_CHUNKS - 1; ++i) free(table.More[i]);

    /* A table whose second block is not there yet. */
    memset(&table, 0, sizeof(table));
    CHECK(!Wh600EtwLive(&table, ((ULONGLONG)1 << 32) | (WH600_ETW_SLOTS + 1)));
}

/* ----------------------------------------------------------- power settings */

static void powerSettings(void)
{
    static const GUID source = { 0x5d3e9a59, 0xe9d5, 0x4b00, { 0xa6,0xbd,0xff,0x34,0xff,0x51,0x65,0x48 } };
    static const GUID monitor = { 0x02731015, 0x4510, 0x4526, { 0x99,0xe6,0xe5,0xa1,0x7e,0xbd,0x1a,0xea } };
    static const GUID battery = { 0xa7ad8041, 0xb45a, 0x4cae, { 0x87,0xa3,0xee,0xcb,0xb4,0x68,0xa9,0xe1 } };
    static const GUID away = { 0x98a7f580, 0x01f7, 0x48aa, { 0x9c,0x0f,0x44,0x35,0x2c,0x29,0xe5,0xc0 } };
    static const GUID standby = { 0x29f6c1db, 0x86da, 0x48c5, { 0x9f,0xdb,0xf2,0xb6,0x7b,0x1f,0x44,0xda } };
    static const GUID personality = { 0x245d8541, 0x3943, 0x4422, { 0xb0,0x25,0x13,0xa7,0x84,0xf6,0x79,0xb7 } };
    static const GUID scheme = { 0x31f9f286, 0x5084, 0x42fe, { 0xb7,0x20,0x2b,0x02,0x64,0x99,0x37,0x63 } };
    static const GUID lid = { 0xba3e0f4d, 0xb817, 0x4094, { 0xa2,0xd1,0xd5,0x63,0x79,0xe6,0xa0,0xf3 } };
    const ULONG *value;
    const GUID *guid;
    ULONG bytes = 0;
    GUID other = source;
    value = Wh600PowerValue(&source, &bytes);
    CHECK(value && bytes == 4 && *value == 0);
    value = Wh600PowerValue(&monitor, &bytes);
    CHECK(value && bytes == 4 && *value == 1);
    bytes = 77;
    CHECK(!Wh600PowerValue(&battery, &bytes) && !Wh600PowerValue(&away, &bytes) && bytes == 77);
    value = Wh600PowerValue(&standby, &bytes);
    CHECK(value && bytes == 4 && *value == 0);
    guid = Wh600PowerValue(&personality, &bytes);
    CHECK(guid && bytes == sizeof(GUID) && guid->Data1 == 0x8c5e7fda && guid->Data4[7] == 0x5c);
    CHECK(Wh600PowerValue(&scheme, &bytes) == guid && bytes == sizeof(GUID));
    bytes = 77;
    CHECK(!Wh600PowerValue(&lid, &bytes) && bytes == 77);
    other.Data4[7] ^= 1;
    CHECK(!Wh600PowerValue(&other, &bytes));
}

/* --------------------------------------------------------- line interrupts */

typedef struct { ULONG Vector; KIRQL Irql, Synchronize; PKSPIN_LOCK Lock; PVOID Context; BOOLEAN Live, Share; KINTERRUPT Object; } LINE;
static LINE lines[8];
static unsigned connects, order[8], disconnects, failAt = 99;
static WH600_LINE offered[4];
static unsigned offeredCount, fired;

/* Whether a connected line's lock is in BLOCK, the last one allocated. */
static int liveIn(const VOID *block)
{
    unsigned i;
    for (i = 0; i < 8; ++i)
        if (lines[i].Live && (const char *)lines[i].Lock >= (const char *)block &&
            (const char *)lines[i].Lock < (const char *)block + lastBytes) return 1;
    return 0;
}

/* The device's resources: a memory range before each line, and the third
 * line in a second full descriptor. */
static PCM_RESOURCE_LIST resources(void)
{
    static ULONG_PTR bytes[128];
    PCM_RESOURCE_LIST list = (PCM_RESOURCE_LIST)bytes;
    PCM_FULL_RESOURCE_DESCRIPTOR full = list->List;
    unsigned i;
    memset(bytes, 0, sizeof(bytes));
    list->Count = 1;
    for (i = 0; i < offeredCount; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d;
        if (i == 2) {
            /* Device-specific data ends the first list. */
            d = &full->PartialResourceList.PartialDescriptors[full->PartialResourceList.Count++];
            d->Type = CmResourceTypeDeviceSpecific;
            d->u.DeviceSpecificData.DataSize = 12;
            memset(d + 1, 0xff, 12);
            full = (PCM_FULL_RESOURCE_DESCRIPTOR)((char *)(d + 1) + 12);
            ++list->Count;
        }
        d = &full->PartialResourceList.PartialDescriptors[full->PartialResourceList.Count];
        d[0].Type = CmResourceTypeMemory;
        d[0].u.Memory.Length = 0x1000;
        d[1].Type = CmResourceTypeInterrupt;
        d[1].ShareDisposition = offered[i].Share ? CmResourceShareShared : CmResourceShareDeviceExclusive;
        d[1].Flags = offered[i].Mode == Latched ? CM_RESOURCE_INTERRUPT_LATCHED : 0;
        d[1].u.Interrupt.Level = offered[i].Irql;
        d[1].u.Interrupt.Vector = offered[i].Vector;
        d[1].u.Interrupt.Affinity = offered[i].Mask;
        full->PartialResourceList.Count += 2;
    }
    return list;
}

/* An interrupt on every line that is connected, as the kernel delivers it:
 * under the connection's lock, which must be there and free. */
static void fire(PKSERVICE_ROUTINE routine)
{
    unsigned i;
    for (i = 0; i < 8; ++i) {
        if (!lines[i].Live) continue;
        if (lines[i].Lock) {
            CHECK(!*lines[i].Lock);
            *lines[i].Lock = 1;
        }
        routine(&lines[i].Object, lines[i].Context);
        if (lines[i].Lock) *lines[i].Lock = 0;
    }
}

static BOOLEAN isr(PKINTERRUPT interrupt, PVOID context)
{
    CHECK(interrupt && context == (PVOID)order);
    ++fired;
    return FALSE;
}

static NTSTATUS NTAPI connectIrq(PKINTERRUPT *object, PKSERVICE_ROUTINE routine, PVOID context, PKSPIN_LOCK lock,
    ULONG vector, KIRQL level, KIRQL synchronize, KINTERRUPT_MODE mode, BOOLEAN share, KAFFINITY mask, BOOLEAN floating)
{
    LINE *line = &lines[connects];
    CHECK(routine == (PKSERVICE_ROUTINE)isr && mask == 1 && mode == LevelSensitive && !floating);
    /* A line that is connected may interrupt before the next one is. */
    fire((PKSERVICE_ROUTINE)isr);
    if (connects == failAt) {
        *object = (PKINTERRUPT)&connects;   /* what a failure leaves is not defined */
        return STATUS_INVALID_PARAMETER;
    }
    ++connects;
    line->Vector = vector;
    line->Irql = level;
    line->Synchronize = synchronize;
    line->Lock = lock;
    line->Context = context;
    line->Share = share;
    line->Live = TRUE;
    *object = &line->Object;
    /* It may also interrupt before its own connect returns. */
    fire((PKSERVICE_ROUTINE)isr);
    return STATUS_SUCCESS;
}

static VOID NTAPI disconnectIrq(PKINTERRUPT object)
{
    unsigned i;
    for (i = 0; i < 8 && &lines[i].Object != object; ++i) ;
    CHECK(i < 8 && lines[i].Live);
    fire((PKSERVICE_ROUTINE)isr);
    /* The set's lock lives until its last line is gone. */
    if (lines[i].Lock) CHECK(!*lines[i].Lock);
    lines[i].Live = FALSE;
    order[disconnects++] = i;
}

static NTSTATUS lineConnect(PKINTERRUPT *object, PKSPIN_LOCK lock, KIRQL synchronize)
{
    connects = disconnects = 0;
    memset(lines, 0, sizeof(lines));
    fired = 0;
    *object = (PKINTERRUPT)&fired;
    return Wh600ConnectLines(connectIrq, disconnectIrq, resources(), object, (PKSERVICE_ROUTINE)isr, order,
                             lock, synchronize, FALSE);
}

static void lineInterrupts(void)
{
    PKINTERRUPT object, second;
    KSPIN_LOCK own = 0;
    unsigned i, before = pool;
    Wh600LinesInit();
    for (i = 0; i < 4; ++i) {
        offered[i].Vector = 0x30 + i;
        offered[i].Irql = (KIRQL)(i == 1 ? 20 : 10 + i);
        offered[i].Mode = LevelSensitive;
        offered[i].Share = TRUE;
        offered[i].Mask = 1;
    }
    offeredCount = 0;
    CHECK(lineConnect(&object, NULL, 0) == STATUS_NOT_FOUND && !connects && !object);

    /* One line: the kernel's own object, nothing kept. */
    offeredCount = 1;
    CHECK(lineConnect(&object, NULL, 0) == STATUS_SUCCESS && connects == 1 && pool == before);
    CHECK(object == &lines[0].Object && lines[0].Synchronize == 10 && !lines[0].Lock && lines[0].Context == order && lines[0].Share);
    Wh600DisconnectLines(disconnectIrq, object);
    CHECK(disconnects == 1 && !lines[0].Live);
    CHECK(lineConnect(&object, &own, 15) == STATUS_SUCCESS && lines[0].Synchronize == 15 && lines[0].Lock == &own);
    Wh600DisconnectLines(disconnectIrq, object);
    failAt = 0;
    CHECK(lineConnect(&object, NULL, 0) == STATUS_INVALID_PARAMETER && !object && !disconnects);
    failAt = 99;

    /* Three lines: one lock, the highest IRQL, one object to take down. */
    offeredCount = 3;
    CHECK(lineConnect(&object, NULL, 0) == STATUS_SUCCESS && connects == 3 && pool == before + 1);
    CHECK(object == &lines[0].Object);
    for (i = 0; i < 3; ++i)
        CHECK(lines[i].Vector == 0x30 + i && lines[i].Irql == offered[i].Irql &&
              lines[i].Synchronize == 20 && lines[i].Lock && lines[i].Lock == lines[0].Lock);
    second = &lines[1].Object;
    CHECK(second != object);
    CHECK(fired == 3 + 6);
    Wh600DisconnectLines(disconnectIrq, object);
    CHECK(fired == 3 + 6 + 6);
    CHECK(disconnects == 3 && order[2] == 0 && pool == before);
    CHECK(!lines[0].Live && !lines[1].Live && !lines[2].Live);

    CHECK(lineConnect(&object, &own, 0) == STATUS_SUCCESS && lines[0].Lock == &own && lines[2].Lock == &own);
    Wh600DisconnectLines(disconnectIrq, object);
    CHECK(pool == before);

    /* A line that fails takes the earlier ones down with it. */
    for (failAt = 0; failAt < 3; ++failAt) {
        CHECK(lineConnect(&object, NULL, 0) == STATUS_INVALID_PARAMETER);
        CHECK(!object && connects == failAt && disconnects == failAt && pool == before);
    }
    failAt = 99;
    poolLeft = 0;
    CHECK(lineConnect(&object, NULL, 0) == STATUS_INSUFFICIENT_RESOURCES && !connects);
    poolLeft = 1000;
    CHECK(irql == PASSIVE_LEVEL && !locked);
}

/* ------------------------------------------------------------- pure answers */

static void answers(void)
{
    unsigned long seed = 1, value, before, version;
    unsigned i, low = 0, high = 0;
    version = WH600_CONNECT_MESSAGE;
    CHECK(Wh600ConnectRefusal(&version) == 0xc0000225UL && version == WH600_CONNECT_MESSAGE);
    version = 0;
    CHECK(Wh600ConnectRefusal(&version) == 0xc00000bbUL && version == WH600_CONNECT_MESSAGE);
    version = 9;
    CHECK(Wh600ConnectRefusal(&version) == 0xc00000bbUL && version == WH600_CONNECT_MESSAGE);
    /* What Windows 7 answers. */
    CHECK(Wh600NtDdiAvailable(0x05000000UL, 0x06010000UL) && Wh600NtDdiAvailable(0x06010000UL, 0x06010000UL));
    CHECK(!Wh600NtDdiAvailable(0x06020000UL, 0x06010000UL));
    CHECK(!Wh600NtDdiAvailable(0x05010200UL, 0x06010000UL) && !Wh600NtDdiAvailable(0x06010001UL, 0x06010000UL));
    CHECK(Wh600ExportRequirement("ObDereferenceObjectDeferDelete") == WH600_DEFER_DELETE &&
          Wh600PrefersNative(WH600_DEFER_DELETE));

    CHECK(Wh600ServicePackInstalled(0x06010000UL, 0x06010000UL));
    CHECK(!Wh600ServicePackInstalled(0x06010100UL, 0x06010000UL));
    CHECK(!Wh600ServicePackInstalled(0x06000100UL, 0x06010000UL));
    CHECK(!Wh600ServicePackInstalled(0x06000000UL, 0x06010000UL));
    CHECK(!Wh600ServicePackInstalled(0x05010300UL, 0x06010000UL));
    CHECK(!Wh600ServicePackInstalled(0x06020000UL, 0x06010000UL));
    CHECK(Wh600ServicePackInstalled(0x05010200UL, 0x05010300UL) && Wh600ServicePackInstalled(0x05010300UL, 0x05010300UL));
    CHECK(!Wh600ServicePackInstalled(0x05010300UL, 0x05010200UL));

    for (i = 0; i < 100000; ++i) {
        before = seed;
        value = Wh600NextRandom(&seed);
        CHECK(value == seed && seed != before && value <= 0x7ffffffeUL);
        if (value < 0x40000000UL) ++low; else ++high;
    }
    CHECK(low > 45000 && high > 45000);
    /* The seed whose next value is MAXLONG itself. */
    for (seed = 0, i = 0; i < 31; ++i)
        if (((seed * 214013UL + 2531011UL) & ((2UL << i) - 1)) != (0x7fffffffUL & ((2UL << i) - 1))) seed |= 1UL << i;
    CHECK(((seed * 214013UL + 2531011UL) & 0x7fffffffUL) == 0x7fffffffUL);
    CHECK(Wh600NextRandom(&seed) < 0x7fffffffUL);
}

int main(void)
{
    deferred();
    providers();
    powerSettings();
    lineInterrupts();
    answers();
    printf("h600use: %u checks passed\n", checks);
    return 0;
}
