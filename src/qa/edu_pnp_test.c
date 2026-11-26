/* Host test of WKEDUPNP.SYS's logic (src/qa/edu_pnp_core.c; design record
 * 0009, section 5.4): the real core over a model of QEMU's edu device (its
 * registers, its RAM, DMA through a common buffer and the two interrupt
 * causes) and of the operations edu_pnp.c gives it. The translated resource
 * list is the only source of the registers' address, the interrupt's vector,
 * level, affinity, sharing and mode; what the model records shows that nothing
 * else was used, and that everything taken was given back.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "ntddk.h"
#include "edu_pnp_core.h"

#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xc000000eL)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018L)
#define STATUS_DEVICE_DATA_ERROR ((NTSTATUS)0xc000009cL)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5L)
#define STATUS_DEVICE_CONFIGURATION_ERROR ((NTSTATUS)0xc0000182L)

static int failures, checks;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------ the model */

enum { FAIL_NONE, FAIL_MAP, FAIL_ID, FAIL_MISMATCH, FAIL_DMA_STUCK, FAIL_ALLOC, FAIL_HIGH, FAIL_CONNECT,
       FAIL_SILENT, FAIL_WRONG_CAUSE, FAIL_MASTER, FAIL_LATE_CONNECT, FAIL_NO_MASTER_DMA, FAIL_MASTER_OFF };

#define RAM_BASE 0x40000UL
#define RAM_SIZE 0x1000UL          /* QEMU's edu: one page of RAM behind 0x40000 */
#define BUS_ADDRESS 0x01234000UL

typedef struct {
    int fail;
    unsigned char ram[RAM_SIZE];
    unsigned char buffer[8192];
    ULONG status, source, target, count, command;
    int mapped, unmapped, mapCalls;
    PHYSICAL_ADDRESS mapStart;
    ULONG mapLength;
    int allocated, freed, master, masterOn, masterOff, mastered;
    int connected, disconnected, connectCalls, live;
    ULONG vector, level, affinity;
    BOOLEAN shared, latched;
    WK_EDUPNP_ISR isr;
    PVOID isrContext;
    int isrCalls, isrTrue, isrFalse;
    int delays, spurious, spuriousTaken;
    int stray, dmaOutsideMaster;
    char lastReport[64];
    ULONG lastResult;
    int sawResult;
} MODEL;

static MODEL m;
static unsigned char regsMemory[16];

static void dma(void)
{
    ULONG i;
    if (!m.mastered) ++m.dmaOutsideMaster;
    if (m.fail == FAIL_DMA_STUCK) return;       /* run bit stays set */
    if (!(m.command & 2)) {                      /* host memory to the device's RAM */
        if (m.source < BUS_ADDRESS || m.source - BUS_ADDRESS + m.count > sizeof(m.buffer) ||
            m.target < RAM_BASE || m.target - RAM_BASE + m.count > RAM_SIZE) { ++m.stray; return; }
        memcpy(m.ram + (m.target - RAM_BASE), m.buffer + (m.source - BUS_ADDRESS), m.count);
    } else {                                     /* the device's RAM to host memory */
        if (m.target < BUS_ADDRESS || m.target - BUS_ADDRESS + m.count > sizeof(m.buffer) ||
            m.source < RAM_BASE || m.source - RAM_BASE + m.count > RAM_SIZE) { ++m.stray; return; }
        memcpy(m.buffer + (m.target - BUS_ADDRESS), m.ram + (m.source - RAM_BASE), m.count);
        if (m.fail == FAIL_MISMATCH) for (i = 0; i < 5; ++i) m.buffer[m.target - BUS_ADDRESS + 100 * i] ^= 0xff;
    }
    m.command &= ~1UL;
}

static PVOID opMap(PVOID c, PHYSICAL_ADDRESS start, ULONG length)
{
    (void)c;
    ++m.mapCalls;
    m.mapStart = start;
    m.mapLength = length;
    if (m.fail == FAIL_MAP) return NULL;
    ++m.mapped;
    return regsMemory;
}

static VOID opUnmap(PVOID c, PVOID registers, ULONG length)
{
    (void)c; (void)length;
    CHECK(registers == regsMemory);
    ++m.unmapped;
}

static ULONG opRead(PVOID c, PVOID registers, ULONG offset)
{
    (void)c;
    CHECK(registers == regsMemory);
    switch (offset) {
    case 0x00: return m.fail == FAIL_ID ? 0x12340001UL : 0x010000edUL;
    case 0x24: return m.status;
    case 0x80: return m.source;
    case 0x88: return m.target;
    case 0x90: return m.count;
    case 0x98: return m.command;
    }
    return 0xffffffffUL;
}

static void raise(ULONG value)
{
    ULONG cause = value;
    if (m.fail == FAIL_WRONG_CAUSE) cause = value == 1 ? 2 : 1;
    m.status |= cause;
    if (m.fail == FAIL_SILENT || !m.live) return;
    ++m.isrCalls;
    if (m.isr(NULL, m.isrContext)) ++m.isrTrue;
    else ++m.isrFalse;
}

static VOID opWrite(PVOID c, PVOID registers, ULONG offset, ULONG value)
{
    (void)c;
    CHECK(registers == regsMemory);
    switch (offset) {
    case 0x60: raise(value); break;
    case 0x64: m.status &= ~value; break;
    case 0x80: m.source = value; break;
    case 0x88: m.target = value; break;
    case 0x90: m.count = value; break;
    case 0x98: m.command = value; if (value & 1) dma(); break;
    default: ++m.stray; break;
    }
}

static NTSTATUS opMaster(PVOID c, BOOLEAN enable)
{
    (void)c;
    ++m.master;
    if (enable) {
        ++m.masterOn;
        if (m.fail == FAIL_MASTER) return STATUS_DEVICE_CONFIGURATION_ERROR;
        m.mastered = 1;
    } else {
        ++m.masterOff;
        if (m.fail == FAIL_MASTER_OFF) return STATUS_DEVICE_CONFIGURATION_ERROR;
        m.mastered = 0;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS opAllocate(PVOID c, ULONG length, PVOID *address, ULONG *bus)
{
    (void)c;
    CHECK(length == 8192);
    if (m.fail == FAIL_ALLOC) return STATUS_INSUFFICIENT_RESOURCES;
    ++m.allocated;
    memset(m.buffer, 0xcc, sizeof(m.buffer));
    *address = m.buffer;
    *bus = m.fail == FAIL_HIGH ? 0x10000000UL : BUS_ADDRESS;
    return STATUS_SUCCESS;
}

static VOID opFree(PVOID c) { (void)c; ++m.freed; }

static NTSTATUS opConnect(PVOID c, ULONG vector, ULONG level, KAFFINITY affinity, BOOLEAN shared,
    BOOLEAN latched, WK_EDUPNP_ISR routine, PVOID isrContext, PVOID *handle)
{
    (void)c;
    ++m.connectCalls;
    if (m.fail == FAIL_CONNECT) return STATUS_INVALID_PARAMETER;
    if (m.fail == FAIL_LATE_CONNECT && m.connected == 1) return STATUS_INVALID_PARAMETER;
    ++m.connected;
    m.live = 1;
    m.vector = vector;
    m.level = level;
    m.affinity = (ULONG)affinity;
    m.shared = shared;
    m.latched = latched;
    m.isr = routine;
    m.isrContext = isrContext;
    *handle = &m.live;
    /* A shared line may deliver an interrupt that is not the device's: the
     * routine answers not ours and acknowledges nothing. */
    ++m.spurious;
    if (routine(NULL, isrContext)) ++m.spuriousTaken;
    return STATUS_SUCCESS;
}

static VOID opDisconnect(PVOID c, PVOID handle)
{
    (void)c;
    CHECK(handle == &m.live);
    ++m.disconnected;
    m.live = 0;
}

static VOID opDelay(PVOID c) { (void)c; ++m.delays; }

static VOID opReport(PVOID c, const char *label, ULONG value)
{
    (void)c;
    strncpy(m.lastReport, label, sizeof(m.lastReport) - 1);
    if (!strcmp(label, "result ")) { m.sawResult = 1; m.lastResult = value; }
}

static const WK_EDUPNP_OPS ops = { NULL, opMap, opUnmap, opRead, opWrite, opMaster, opAllocate, opFree,
    opConnect, opDisconnect, opDelay, opReport };

/* ----------------------------------------------------- the resource list */

typedef struct { unsigned char bytes[1024]; } LIST_BYTES;

static void descriptor(CM_PARTIAL_RESOURCE_DESCRIPTOR *d, int type)
{
    memset(d, 0, sizeof(*d));
    d->Type = (UCHAR)type;
    switch (type) {
    case CmResourceTypeMemory:
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->u.Memory.Start.QuadPart = 0xfebc0000LL;
        d->u.Memory.Length = 0x100000;
        break;
    case CmResourceTypePort:
        d->ShareDisposition = CmResourceShareDeviceExclusive;
        d->Flags = CM_RESOURCE_PORT_IO;
        d->u.Port.Start.QuadPart = 0xc000;
        d->u.Port.Length = 0x20;
        break;
    case CmResourceTypeInterrupt:
        d->ShareDisposition = CmResourceShareShared;
        d->Flags = CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE;
        d->u.Interrupt.Level = 0x3c;
        d->u.Interrupt.Vector = 11;
        d->u.Interrupt.Affinity = 1;
        break;
    }
}

static CM_PARTIAL_RESOURCE_DESCRIPTOR *at(PCM_RESOURCE_LIST list, int index)
{
    CM_PARTIAL_RESOURCE_DESCRIPTOR *first = list->List[0].PartialResourceList.PartialDescriptors;
    return (CM_PARTIAL_RESOURCE_DESCRIPTOR *)((char *)first + (size_t)index * sizeof(*first));
}

/* One full descriptor of the given types in order. */
static PCM_RESOURCE_LIST build(LIST_BYTES *store, const int *types, int count)
{
    PCM_RESOURCE_LIST list = (PCM_RESOURCE_LIST)store;
    int i;
    memset(store, 0, sizeof(*store));
    list->Count = 1;
    list->List[0].InterfaceType = PCIBus;
    list->List[0].BusNumber = 0;
    list->List[0].PartialResourceList.Version = 1;
    list->List[0].PartialResourceList.Revision = 1;
    list->List[0].PartialResourceList.Count = (ULONG)count;
    for (i = 0; i < count; ++i) descriptor(at(list, i), types[i]);
    return list;
}

static const int memIrq[] = { CmResourceTypeMemory, CmResourceTypeInterrupt };

static NTSTATUS run(int fail, PCM_RESOURCE_LIST list)
{
    memset(&m, 0, sizeof(m));
    m.fail = fail;
    return WkEduPnpRun(&ops, list);
}

static void balanced(void)
{
    CHECK(m.mapped == m.unmapped);
    CHECK(m.connected == m.disconnected);
    CHECK(m.live == 0);
    CHECK(m.mastered == 0);
    CHECK(m.stray == 0);
}

int main(void)
{
    LIST_BYTES store;
    PCM_RESOURCE_LIST list;
    NTSTATUS status;
    CM_PARTIAL_RESOURCE_DESCRIPTOR *d;
    int order[3], second;

    /* A whole run, every value from the resources. */
    list = build(&store, memIrq, 2);
    status = run(FAIL_NONE, list);
    CHECK(status == STATUS_SUCCESS);
    CHECK(m.mapCalls == 1 && m.mapStart.QuadPart == 0xfebc0000LL);
    CHECK(m.mapLength == 4096);                 /* a page of the megabyte window */
    CHECK(m.allocated == 1 && m.freed == 1);
    CHECK(m.masterOn == 1 && m.masterOff == 1);
    CHECK(m.dmaOutsideMaster == 0);
    CHECK(m.connectCalls == 2 && m.connected == 2 && m.disconnected == 2);
    CHECK(m.vector == 11 && m.level == 0x3c && m.affinity == 1);
    CHECK(m.shared == TRUE && m.latched == FALSE);
    CHECK(m.isrCalls == 2 && m.isrTrue == 2 && m.isrFalse == 0);
    CHECK(m.status == 0);
    CHECK(m.sawResult && m.lastResult == 0);
    CHECK(m.delays == 0);                       /* the model completes at once */
    balanced();
    /* The device's RAM holds the pattern the buffer's first block carried. */
    CHECK(m.ram[0] == 0x5b && m.ram[1] == (unsigned char)(37 + 0x5b));

    /* Other values of the same resources reach the connection. */
    list = build(&store, memIrq, 2);
    d = at(list, 1);
    d->ShareDisposition = CmResourceShareDeviceExclusive;
    d->Flags = CM_RESOURCE_INTERRUPT_LATCHED;
    d->u.Interrupt.Level = 0x3a;
    d->u.Interrupt.Vector = 9;
    d->u.Interrupt.Affinity = 3;
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
    CHECK(m.vector == 9 && m.level == 0x3a && m.affinity == 3 && m.shared == FALSE && m.latched == TRUE);
    balanced();

    /* A smaller window is mapped as it is; the one that cannot hold the registers is refused unmapped. */
    list = build(&store, memIrq, 2);
    at(list, 0)->u.Memory.Length = 0x200;
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
    CHECK(m.mapLength == 0x200);
    at(list, 0)->u.Memory.Length = 0x20;
    CHECK(run(FAIL_NONE, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.mapCalls == 0);

    /* Other resources before and between: a port, a second memory window and a second interrupt are not taken. */
    order[0] = CmResourceTypePort; order[1] = CmResourceTypeInterrupt; order[2] = CmResourceTypeMemory;
    list = build(&store, order, 3);
    at(list, 1)->u.Interrupt.Vector = 5;
    at(list, 2)->u.Memory.Start.QuadPart = 0xfd000000LL;
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
    CHECK(m.mapStart.QuadPart == 0xfd000000LL && m.vector == 5);
    balanced();
    {
        int more[4];
        more[0] = CmResourceTypeMemory; more[1] = CmResourceTypeInterrupt;
        more[2] = CmResourceTypeMemory; more[3] = CmResourceTypeInterrupt;
        list = build(&store, more, 4);
        at(list, 2)->u.Memory.Start.QuadPart = 0xfd000000LL;
        at(list, 3)->u.Interrupt.Vector = 5;
        CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
        CHECK(m.mapStart.QuadPart == 0xfebc0000LL && m.vector == 11);
    }

    /* The resources are in the second full descriptor. */
    {
        PCM_RESOURCE_LIST two = (PCM_RESOURCE_LIST)&store;
        CM_FULL_RESOURCE_DESCRIPTOR *full;
        memset(&store, 0, sizeof(store));
        two->Count = 2;
        two->List[0].PartialResourceList.Count = 1;
        descriptor(at(two, 0), CmResourceTypePort);
        full = (CM_FULL_RESOURCE_DESCRIPTOR *)at(two, 1);
        full->InterfaceType = PCIBus;
        full->PartialResourceList.Count = 2;
        descriptor(&full->PartialResourceList.PartialDescriptors[0], CmResourceTypeMemory);
        descriptor((CM_PARTIAL_RESOURCE_DESCRIPTOR *)((char *)full->PartialResourceList.PartialDescriptors +
            sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)), CmResourceTypeInterrupt);
        CHECK(run(FAIL_NONE, two) == STATUS_SUCCESS);
        CHECK(m.mapStart.QuadPart == 0xfebc0000LL && m.vector == 11);
    }

    /* A device-specific descriptor with data in the first full descriptor: the second one is found after the data. */
    {
        PCM_RESOURCE_LIST two = (PCM_RESOURCE_LIST)&store;
        CM_FULL_RESOURCE_DESCRIPTOR *full;
        unsigned char *data;
        memset(&store, 0, sizeof(store));
        two->Count = 2;
        two->List[0].PartialResourceList.Count = 1;
        descriptor(at(two, 0), CmResourceTypeDeviceSpecific);
        at(two, 0)->u.DeviceSpecificData.DataSize = 24;
        data = (unsigned char *)at(two, 1);
        memset(data, 0xee, 24);                 /* the data: no full descriptor */
        full = (CM_FULL_RESOURCE_DESCRIPTOR *)(data + 24);
        full->InterfaceType = PCIBus;
        full->PartialResourceList.Count = 2;
        descriptor(&full->PartialResourceList.PartialDescriptors[0], CmResourceTypeMemory);
        descriptor((CM_PARTIAL_RESOURCE_DESCRIPTOR *)((char *)full->PartialResourceList.PartialDescriptors +
            sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)), CmResourceTypeInterrupt);
        CHECK(run(FAIL_NONE, two) == STATUS_SUCCESS);
        CHECK(m.mapStart.QuadPart == 0xfebc0000LL && m.vector == 11);
    }

    /* No list, no memory, no interrupt: refused before anything is touched. */
    CHECK(run(FAIL_NONE, NULL) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.mapCalls == 0 && m.master == 0 && m.connectCalls == 0);
    second = CmResourceTypeMemory;
    list = build(&store, &second, 1);
    CHECK(run(FAIL_NONE, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.mapCalls == 0 && m.master == 0 && m.connectCalls == 0);
    second = CmResourceTypeInterrupt;
    list = build(&store, &second, 1);
    CHECK(run(FAIL_NONE, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.mapCalls == 0 && m.master == 0 && m.connectCalls == 0);
    list = build(&store, memIrq, 0);
    CHECK(run(FAIL_NONE, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.mapCalls == 0);

    list = build(&store, memIrq, 2);

    /* The mapping refused. */
    CHECK(run(FAIL_MAP, list) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(m.mapped == 0 && m.unmapped == 0 && m.master == 0 && m.connectCalls == 0);

    /* Not the edu device: nothing mastered, nothing connected, unmapped. */
    CHECK(run(FAIL_ID, list) == STATUS_NO_SUCH_DEVICE);
    CHECK(m.master == 0 && m.allocated == 0 && m.connectCalls == 0);
    balanced();

    /* The buffer refused, beyond the device's reach, the bus master refused. */
    CHECK(run(FAIL_ALLOC, list) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(m.master == 0 && m.connectCalls == 0);
    balanced();
    CHECK(run(FAIL_HIGH, list) == STATUS_CONFLICTING_ADDRESSES);
    CHECK(m.allocated == 1 && m.freed == 1 && m.master == 0 && m.connectCalls == 0);
    balanced();
    CHECK(run(FAIL_MASTER, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.allocated == 1 && m.freed == 0 && m.connectCalls == 0);   /* kept for the owner to free */
    CHECK(m.unmapped == 1 && m.mastered == 0);

    /* Mastering not shown off after a good transfer: the buffer is kept, nothing connected. */
    CHECK(run(FAIL_MASTER_OFF, list) == STATUS_DEVICE_CONFIGURATION_ERROR);
    CHECK(m.allocated == 1 && m.freed == 0 && m.connectCalls == 0 && m.unmapped == 1);

    /* A readback that differs; a DMA that never ends keeps its buffer and ends mastering. */
    CHECK(run(FAIL_MISMATCH, list) == STATUS_DEVICE_DATA_ERROR);
    CHECK(m.freed == 1 && m.masterOff == 1 && m.connectCalls == 0);
    balanced();
    CHECK(run(FAIL_DMA_STUCK, list) == STATUS_IO_TIMEOUT);
    CHECK(m.allocated == 1 && m.freed == 0 && m.masterOff == 1 && m.connectCalls == 0);
    CHECK(m.delays == 300);
    CHECK(m.unmapped == 1 && m.mastered == 0);

    /* An interrupt that is refused, never comes, or comes with the other cause. */
    CHECK(run(FAIL_CONNECT, list) == STATUS_INVALID_PARAMETER);
    CHECK(m.connected == 0 && m.freed == 1);
    balanced();
    CHECK(run(FAIL_LATE_CONNECT, list) == STATUS_INVALID_PARAMETER);
    CHECK(m.connected == 1 && m.disconnected == 1 && m.isrTrue == 1);
    balanced();
    CHECK(run(FAIL_SILENT, list) == STATUS_IO_TIMEOUT);
    CHECK(m.delays == 200 && m.isrCalls == 0 && m.connected == 1 && m.disconnected == 1);
    CHECK(m.status == 0);                       /* lowered before the routine went */
    balanced();
    CHECK(run(FAIL_WRONG_CAUSE, list) == STATUS_DEVICE_DATA_ERROR);
    CHECK(m.connected == 1 && m.disconnected == 1);
    balanced();

    /* A routine called with nothing pending answered not ours at each connection. */
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
    CHECK(m.spurious == 2 && m.spuriousTaken == 0);

    /* Two successive runs on the same resources (each starts a fresh model: the driver's own state is not modelled). */
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);
    CHECK(run(FAIL_NONE, list) == STATUS_SUCCESS);

    printf("edu_pnp_test: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
