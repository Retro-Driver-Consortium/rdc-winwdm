/* The logic of WKEDUPNP.SYS (edu_pnp_core.h): the registers, the interrupt
 * and the DMA buffer all come from what IRP_MN_START_DEVICE's translated
 * resources and the driver's operations give; nothing is found by scanning
 * the bus or reading the firmware's tables, as the EDU probe WKEDUIRQ.SYS
 * does (edu_dma.c, edu_interrupt.c). The device and its registers are
 * QEMU's edu (hw/misc/edu.c): 0x00 identification, 0x24 interrupt status,
 * 0x60 raise (the two causes the test uses are raised by software through it,
 * masks 1 and 2; they are not the device's factorial and DMA-completion causes),
 * 0x64 acknowledge, 0x80 DMA source, 0x88 destination, 0x90
 * count, 0x98 command (bit 0 run, bit 1 direction, bit 2 interrupt at the
 * end); the device's own RAM at 0x40000, its DMA reach 28 bits.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "edu_pnp_core.h"

#ifndef STATUS_NO_SUCH_DEVICE
#define STATUS_NO_SUCH_DEVICE ((NTSTATUS)0xc000000eL)
#endif
#ifndef STATUS_CONFLICTING_ADDRESSES
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018L)
#endif
#ifndef STATUS_DEVICE_DATA_ERROR
#define STATUS_DEVICE_DATA_ERROR ((NTSTATUS)0xc000009cL)
#endif
#ifndef STATUS_IO_TIMEOUT
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xc00000b5L)
#endif
#ifndef STATUS_DEVICE_CONFIGURATION_ERROR
#define STATUS_DEVICE_CONFIGURATION_ERROR ((NTSTATUS)0xc0000182L)
#endif

#define REG_ID      0x00
#define REG_STATUS  0x24
#define REG_RAISE   0x60
#define REG_ACK     0x64
#define REG_SOURCE  0x80
#define REG_TARGET  0x88
#define REG_COUNT   0x90
#define REG_COMMAND 0x98
#define EDU_RAM     0x40000UL
#define BLOCK_SIZE  4096
#define BUS_LIMIT   0x0fffffffUL
#define MAP_BYTES   4096

typedef struct {
    const WK_EDUPNP_OPS *Ops;
    PVOID Registers;
    volatile ULONG Handled;
    volatile ULONG LastCause;
} EDU_IRQ;

static BOOLEAN NTAPI eduIsr(PVOID interrupt, PVOID context)
{
    EDU_IRQ *irq = context;
    ULONG cause = irq->Ops->Read(irq->Ops->Context, irq->Registers, REG_STATUS) & 3;
    (void)interrupt;
    if (!cause) return FALSE;                   /* not the device's, or already taken */
    irq->Ops->Write(irq->Ops->Context, irq->Registers, REG_ACK, cause);
    irq->LastCause = cause;
    ++irq->Handled;
    return TRUE;
}

static unsigned char pattern(unsigned index)
{
    return (unsigned char)(index * 37 + (index >> 3) + 0x5b);
}

static BOOLEAN transfer(const WK_EDUPNP_OPS *ops, PVOID regs, ULONG from, ULONG to, ULONG command)
{
    unsigned attempt;
    ops->Write(ops->Context, regs, REG_SOURCE, from);
    ops->Write(ops->Context, regs, REG_TARGET, to);
    ops->Write(ops->Context, regs, REG_COUNT, BLOCK_SIZE);
    ops->Write(ops->Context, regs, REG_COMMAND, command);
    for (attempt = 0; attempt < 300; ++attempt) {
        if (!(ops->Read(ops->Context, regs, REG_COMMAND) & 1)) return TRUE;
        ops->Delay(ops->Context);
    }
    return FALSE;
}

static NTSTATUS roundTrip(const WK_EDUPNP_OPS *ops, PVOID regs)
{
    PVOID address = NULL;
    volatile unsigned char *bytes;
    ULONG bus = 0, index, differences = 0, checksum = 2166136261UL;
    NTSTATUS status;
    status = ops->Allocate(ops->Context, 2 * BLOCK_SIZE, &address, &bus);
    if (!NT_SUCCESS(status)) return status;
    if (!address || bus > BUS_LIMIT || bus + 2 * BLOCK_SIZE - 1 > BUS_LIMIT) {
        /* Beyond the device's 28-bit reach: nothing is handed to it. */
        ops->Report(ops->Context, "buffer beyond reach ", bus);
        ops->Free(ops->Context);
        return STATUS_CONFLICTING_ADDRESSES;
    }
    bytes = address;
    ops->Report(ops->Context, "buffer length ", 2 * BLOCK_SIZE);
    for (index = 0; index < BLOCK_SIZE; ++index) {
        bytes[index] = pattern(index);
        bytes[BLOCK_SIZE + index] = (unsigned char)~pattern(index);
    }
    status = ops->Master(ops->Context, TRUE);
    if (!NT_SUCCESS(status)) {
        /* Not shown off either: the owner frees the buffer once it is (Free). */
        return status;
    }
    if (!transfer(ops, regs, bus, EDU_RAM, 1)) goto timeout;
    ops->Report(ops->Context, "RAM to EDU bytes ", BLOCK_SIZE);
    /* The original bytes are removed before the independent readback. */
    for (index = 0; index < BLOCK_SIZE; ++index) bytes[index] = 0;
    if (!transfer(ops, regs, EDU_RAM, bus + BLOCK_SIZE, 3)) goto timeout;
    for (index = 0; index < BLOCK_SIZE; ++index) {
        unsigned char value = bytes[BLOCK_SIZE + index];
        if (value != pattern(index)) ++differences;
        checksum = (checksum ^ value) * 16777619UL;
    }
    ops->Report(ops->Context, "EDU to RAM bytes ", BLOCK_SIZE);
    ops->Report(ops->Context, "readback FNV-1a ", checksum);
    ops->Report(ops->Context, "mismatched bytes ", differences);
    if (!NT_SUCCESS(ops->Master(ops->Context, FALSE))) {
        /* Mastering is not shown to be off: the buffer is kept, as after a timeout. */
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    ops->Free(ops->Context);
    return differences ? STATUS_DEVICE_DATA_ERROR : STATUS_SUCCESS;
timeout:
    /* Bus mastering off, the buffer kept: the device may still write to it. The
     * owner frees it by Free once mastering is off (the driver does at removal). */
    ops->Master(ops->Context, FALSE);
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS raiseAndWait(const WK_EDUPNP_OPS *ops, EDU_IRQ *irq, ULONG cause)
{
    ULONG expected = irq->Handled + 1;
    unsigned attempt;
    ops->Write(ops->Context, irq->Registers, REG_RAISE, cause);
    for (attempt = 0; attempt < 200 && irq->Handled < expected; ++attempt)
        ops->Delay(ops->Context);
    if (irq->Handled < expected) return STATUS_IO_TIMEOUT;
    if (irq->Handled != expected || irq->LastCause != cause ||
        ops->Read(ops->Context, irq->Registers, REG_STATUS) != 0)
        return STATUS_DEVICE_DATA_ERROR;
    return STATUS_SUCCESS;
}

static NTSTATUS interrupts(const WK_EDUPNP_OPS *ops, PVOID regs, const CM_PARTIAL_RESOURCE_DESCRIPTOR *line)
{
    EDU_IRQ irq;
    ULONG cause;
    NTSTATUS status = STATUS_SUCCESS;
    irq.Ops = ops;
    irq.Registers = regs;
    irq.Handled = 0;
    irq.LastCause = 0;
    for (cause = 1; cause <= 2; ++cause) {
        PVOID handle = NULL;
        status = ops->Connect(ops->Context, line->u.Interrupt.Vector, line->u.Interrupt.Level,
            line->u.Interrupt.Affinity, (BOOLEAN)(line->ShareDisposition == CmResourceShareShared),
            (BOOLEAN)((line->Flags & CM_RESOURCE_INTERRUPT_LATCHED) != 0), eduIsr, &irq, &handle);
        if (!NT_SUCCESS(status)) break;
        status = raiseAndWait(ops, &irq, cause);
        /* The test line is lowered even after a timeout, before the routine goes. */
        ops->Write(ops->Context, regs, REG_ACK, cause);
        ops->Disconnect(ops->Context, handle);
        ops->Report(ops->Context, "ISR acknowledged mask ", irq.LastCause);
        if (!NT_SUCCESS(status)) break;
    }
    ops->Report(ops->Context, "handled interrupts ", irq.Handled);
    return status;
}

/* The first memory and the first interrupt resource of any full descriptor. */
static NTSTATUS take(PCM_RESOURCE_LIST list, const CM_PARTIAL_RESOURCE_DESCRIPTOR **memory,
    const CM_PARTIAL_RESOURCE_DESCRIPTOR **line)
{
    CM_FULL_RESOURCE_DESCRIPTOR *full;
    ULONG i, j;
    *memory = NULL;
    *line = NULL;
    if (!list) return STATUS_DEVICE_CONFIGURATION_ERROR;
    full = list->List;
    for (i = 0; i < list->Count; ++i) {
        CM_PARTIAL_RESOURCE_LIST *partial = &full->PartialResourceList;
        for (j = 0; j < partial->Count; ++j) {
            const CM_PARTIAL_RESOURCE_DESCRIPTOR *d = &partial->PartialDescriptors[j];
            if (d->Type == CmResourceTypeMemory && !*memory) *memory = d;
            else if (d->Type == CmResourceTypeInterrupt && !*line) *line = d;
        }
        /* A device-specific descriptor is followed by its data, which the next full
         * descriptor comes after. */
        {
            PUCHAR next = (PUCHAR)&partial->PartialDescriptors[partial->Count];
            for (j = 0; j < partial->Count; ++j)
                if (partial->PartialDescriptors[j].Type == CmResourceTypeDeviceSpecific)
                    next += partial->PartialDescriptors[j].u.DeviceSpecificData.DataSize;
            full = (CM_FULL_RESOURCE_DESCRIPTOR *)next;
        }
    }
    return *memory && *line ? STATUS_SUCCESS : STATUS_DEVICE_CONFIGURATION_ERROR;
}

NTSTATUS WkEduPnpRun(const WK_EDUPNP_OPS *ops, PCM_RESOURCE_LIST translated)
{
    const CM_PARTIAL_RESOURCE_DESCRIPTOR *memory, *line;
    PVOID regs;
    ULONG length, id;
    NTSTATUS status;
    status = take(translated, &memory, &line);
    if (!NT_SUCCESS(status)) {
        ops->Report(ops->Context, "no memory or no interrupt in the resources ", (ULONG)status);
        return status;
    }
    ops->Report(ops->Context, "memory start ", memory->u.Memory.Start.LowPart);
    ops->Report(ops->Context, "memory length ", memory->u.Memory.Length);
    ops->Report(ops->Context, "interrupt vector ", line->u.Interrupt.Vector);
    ops->Report(ops->Context, "interrupt level ", line->u.Interrupt.Level);
    ops->Report(ops->Context, "interrupt affinity ", (ULONG)line->u.Interrupt.Affinity);
    length = memory->u.Memory.Length < MAP_BYTES ? memory->u.Memory.Length : MAP_BYTES;
    if (length < REG_COMMAND + 4) return STATUS_DEVICE_CONFIGURATION_ERROR;
    regs = ops->Map(ops->Context, memory->u.Memory.Start, length);
    if (!regs) return STATUS_INSUFFICIENT_RESOURCES;
    id = ops->Read(ops->Context, regs, REG_ID);
    ops->Report(ops->Context, "device ID ", id);
    status = STATUS_NO_SUCH_DEVICE;
    if ((id & 0xffff) == 0xed) {
        status = roundTrip(ops, regs);
        if (NT_SUCCESS(status)) status = interrupts(ops, regs, line);
    }
    ops->Unmap(ops->Context, regs, length);
    ops->Report(ops->Context, "result ", (ULONG)status);
    return status;
}
