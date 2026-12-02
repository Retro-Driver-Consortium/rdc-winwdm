/* HAL bus-data guest probe for QEMU -device edu,addr=06.0.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define EDU_SLOT 6
#define EMPTY_SLOT 31
#define CONFIG_BYTES 256
#define GUARD 0xa5
#define CACHE_LINE_SIZE 0x0c
#define WRITE_WINDOW 0x0a
#define WRITE_WINDOW_BYTES 6

static ULONG checks, failures;

static VOID check(BOOLEAN passed, const char *name, ULONG count)
{
    ++checks;
    if (!passed) ++failures;
    DbgPrint("WWXPPCI: %s %s count=%lu\r\n", name, passed ? "PASS" : "FAIL", count);
}

static BOOLEAN probeWrite(ULONG offset, ULONG length)
{
    UCHAR before[CONFIG_BYTES], after[CONFIG_BYTES];
    UCHAR data[4], changed;
    ULONG i, got, written, restored, same;

    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, before, sizeof(before));
    check((BOOLEAN)(got == sizeof(before)), "read before cache-line write", got);
    if (got != sizeof(before))
        return FALSE;

    /* Only CacheLineSize changes. Carry the saved values for other
     * bytes in the request, away from Status and the BARs. */
    for (i = 0; i < length; ++i)
        data[i] = before[offset + i];
    changed = (UCHAR)(before[CACHE_LINE_SIZE] ^ 0x10);
    data[CACHE_LINE_SIZE - offset] = changed;
    written = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, data, offset, length);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, after, sizeof(after));

    /* Restore even after a short write or readback failure. Include the
     * adjacent bytes in case a bad write changed the neighboring lane. */
    restored = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT,
        before + WRITE_WINDOW, WRITE_WINDOW, WRITE_WINDOW_BYTES);
    DbgPrint("WWXPPCI: cache-line write offset=%lu length=%lu\r\n", offset, length);
    check((BOOLEAN)(written == length), "cache-line write", written);
    same = 1;
    if (got == sizeof(after)) {
        for (i = WRITE_WINDOW; i < WRITE_WINDOW + WRITE_WINDOW_BYTES; ++i)
            if (after[i] != (i == CACHE_LINE_SIZE ? changed : before[i])) same = 0;
    }
    check((BOOLEAN)(got == sizeof(after) && same), "cache-line and neighbors readback", got);
    check((BOOLEAN)(restored == WRITE_WINDOW_BYTES), "cache-line restore", restored);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, after, sizeof(after));
    same = 1;
    if (got == sizeof(after)) {
        for (i = WRITE_WINDOW; i < WRITE_WINDOW + WRITE_WINDOW_BYTES; ++i)
            if (after[i] != before[i]) same = 0;
    }
    check((BOOLEAN)(got == sizeof(after) && same), "restored neighbors readback", got);
    return got == sizeof(after) && same;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UCHAR before[CONFIG_BYTES + 1], after[CONFIG_BYTES + 1];
    ULONG i, got, same;

    (void)driver;
    (void)registry;
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, before, CONFIG_BYTES);
    if (got != CONFIG_BYTES || before[0] != 0x34 || before[1] != 0x12 ||
        before[2] != 0xe8 || before[3] != 0x11) {
        DbgPrint("WWXPPCI: requires QEMU edu at 00:06.0\r\n");
        return STATUS_UNSUCCESSFUL;
    }
    before[CONFIG_BYTES] = GUARD;
    after[CONFIG_BYTES] = GUARD;
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, after, sizeof(after));
    check((BOOLEAN)(got == CONFIG_BYTES && after[CONFIG_BYTES] == GUARD),
          "read clipped to configuration space", got);

    if (!probeWrite(CACHE_LINE_SIZE, 1) || !probeWrite(CACHE_LINE_SIZE - 1, 2) ||
        !probeWrite(CACHE_LINE_SIZE - 1, 4))
        return STATUS_UNSUCCESSFUL;

    /* EDU uses no writable state at the end of configuration space.
     * Send back the values we just read, with one extra byte to clip. */
    got = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, before + 253, 253, 4);
    check((BOOLEAN)(got == 3), "odd write clipped at byte 256", got);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, after, CONFIG_BYTES);
    same = 1;
    if (got == CONFIG_BYTES) {
        for (i = 0; i < CONFIG_BYTES; ++i)
            if (before[i] != after[i]) same = 0;
    }
    check((BOOLEAN)(got == CONFIG_BYTES && same), "EDU configuration preserved", got);

    got = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, before, CONFIG_BYTES, 1);
    check((BOOLEAN)(got == 0), "offset beyond configuration space", got);
    got = HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, before, 253, 0);
    check((BOOLEAN)(got == 0), "zero-length write", got);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT, after, 1);
    check((BOOLEAN)(got == 1 && after[0] == before[0]), "single-byte read", got);

    after[2] = GUARD;
    got = HalGetBusData(PCIConfiguration, 0, EMPTY_SLOT, after, CONFIG_BYTES);
    check((BOOLEAN)(got == 2 && after[0] == 0xff && after[1] == 0xff && after[2] == GUARD),
          "empty slot on bus zero", got);
    got = HalSetBusDataByOffset(PCIConfiguration, 0, EMPTY_SLOT, before, 253, 1);
    check((BOOLEAN)(got == 0), "write to empty slot", got);
    got = HalGetBusData(PCIConfiguration, 255, EDU_SLOT, after, 4);
    check((BOOLEAN)(got == 0), "absent bus", got);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT | 0x100, after, 4);
    check((BOOLEAN)(got == 0), "reserved slot bits", got);
    got = HalGetBusData(PCIConfiguration, 0, EDU_SLOT | 0x20, after, 4);
    check((BOOLEAN)(got == 0), "function 1 of single-function EDU", got);
    got = HalGetBusData(EisaConfiguration, 0, EDU_SLOT, after, sizeof(after));
    check((BOOLEAN)(got == 0), "non-PCI read", got);
    got = HalSetBusDataByOffset(EisaConfiguration, 0, EDU_SLOT, before, 253, 1);
    check((BOOLEAN)(got == 0), "non-PCI write", got);

    DbgPrint("WWXPPCI: %lu checks, %lu failures\r\n", checks, failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
