/* Offset-zero HAL write probe for QEMU EDU at slot 6, bus 0.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define EDU_SLOT 6
#define EMPTY_SLOT 31
#define EDU_VENDOR 0x1234

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    USHORT before = 0, after = 0, empty = 0, value;
    ULONG read, seen, write, offsetWrite, reread, absent, offsetAbsent;

    (void)driver;
    (void)registry;
    read = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, &before, sizeof(before));
    seen = HalGetBusData(PCIConfiguration, 0, EMPTY_SLOT, &empty, sizeof(empty));
    if (read != sizeof(before) || before != EDU_VENDOR || seen != sizeof(empty) || empty != 0xffff) {
        DbgPrint("WWXPBUS: fixture read=%lu vendor=%04x empty=%lu vendor=%04x\r\n",
            read, before, seen, empty);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }

    /* Vendor ID is read-only. Keep the original value in the write buffer
     * so the probe also leaves the fixture intact on a faulty provider. */
    value = before;
    write = HalSetBusData(PCIConfiguration, 0, EDU_SLOT, &value, sizeof(value));
    offsetWrite = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, &value, 0, sizeof(value));
    reread = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, &after, sizeof(after));
    absent = HalSetBusData(PCIConfiguration, 0, EMPTY_SLOT, &value, sizeof(value));
    offsetAbsent = HalSetBusDataByOffset(PCIConfiguration, 0, EMPTY_SLOT, &value, 0, sizeof(value));
    DbgPrint("WWXPBUS: present=%lu/%lu empty=%lu/%lu read=%lu vendor=%04x\r\n",
        write, offsetWrite, absent, offsetAbsent, reread, after);
    if (reread != sizeof(after) || after != before || absent || offsetAbsent ||
        write != offsetWrite || write > sizeof(value))
        return STATUS_UNSUCCESSFUL;

    /* The guest record compares the present-slot count against the offset
     * call and against XP, including a short or refused write. */
    return STATUS_SUCCESS;
}
