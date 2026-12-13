/* Bounds and byte counts for the native prefix-only HAL provider.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wdxpbus.h"
#include "wdxpeisabus.h"

static ULONG asked, answer, calls;
static BOOLEAN absent;
static BOOLEAN cmos;
static BOOLEAN lowMemory;
static ULONG allocations, frees, eisaReads, eisaAnswer, lastSize;

static PVOID allocateEisa(ULONG size)
{
    ++allocations;
    lastSize = size;
    return lowMemory ? NULL : malloc(size);
}

static VOID freeEisa(PVOID buffer)
{
    ++frees;
    free(buffer);
}

static ULONG NTAPI readEisa(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID out, ULONG length)
{
    ULONG i;
    assert(type == EisaConfiguration && bus == 0 && slot == 2 && length == lastSize);
    ++eisaReads;
    for (i = 0; i < length && i < eisaAnswer; ++i) ((PUCHAR)out)[i] = (UCHAR)i;
    return eisaAnswer;
}

static void testEisa(void)
{
    UCHAR out[4] = {0xee, 0xee, 0xee, 0xee};
    assert(!WkXpReadEisaOffset(NULL, allocateEisa, freeEisa, 0, 2, out, 8, 3));
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, NULL, 8, 3));
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 0));
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, WK_XP_EISA_SLOT_BYTES, 1));
    assert(!allocations && !eisaReads && !frees);
    lowMemory = TRUE;
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 3));
    assert(allocations == 1 && !eisaReads && !frees);
    lowMemory = FALSE;
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 3));
    eisaAnswer = 8;
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 3));
    eisaAnswer = 13;
    assert(!WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 3));
    assert(allocations == 4 && eisaReads == 3 && frees == 3 && out[0] == 0xee && out[3] == 0xee);
    eisaAnswer = 12;
    assert(WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 4, 1) == 1);
    assert(lastSize == 12 && out[0] == 4 && out[1] == 0xee);
    eisaAnswer = 10;
    assert(WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, 8, 3) == 2);
    assert(out[0] == 8 && out[1] == 9 && out[2] == 0xee);
    eisaAnswer = WK_XP_EISA_SLOT_BYTES;
    assert(WkXpReadEisaOffset(readEisa, allocateEisa, freeEisa, 0, 2, out, eisaAnswer - 1, 0xffffffffUL) == 1);
    assert(lastSize == WK_XP_EISA_SLOT_BYTES && out[0] == (UCHAR)(eisaAnswer - 1) && out[1] == 9);
    assert(allocations == 7 && eisaReads == 6 && frees == 6);
}

static ULONG NTAPI readNative(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID out, ULONG length)
{
    ULONG i;
    assert(slot == 5);
    assert(cmos ? type == Cmos && bus == 0 : type == PCIConfiguration && bus == 3);
    ++calls;
    asked = length;
    for (i = 0; i < length && i < answer; ++i)
        ((PUCHAR)out)[i] = absent ? 0xff : (UCHAR)(i + 0x30);
    return answer;
}

int main(void)
{
    UCHAR bytes[64];
    memset(bytes, 0xee, sizeof(bytes));
    assert(!WkXpReadBusPrefix(NULL, PCIConfiguration, 3, 5, bytes, 2, 8));
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, NULL, 2, 8));
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 2, 0));
    assert(!WkXpReadBusPrefix(readNative, EisaConfiguration, 3, 5, bytes, 2, 8));
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 0x105, bytes, 2, 8));
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 64, 8));
    assert(!calls && bytes[0] == 0xee);
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 1, 4));
    assert(calls == 1 && asked == 5 && bytes[0] == 0xee);
    absent = TRUE;
    answer = 2;
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 1, 4));
    assert(bytes[0] == 0xee);
    assert(WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 0, 4) == 2);
    assert(bytes[0] == 0xff && bytes[1] == 0xff && bytes[2] == 0xee);
    absent = FALSE;
    answer = 3;
    assert(WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 2, 4) == 1);
    assert(bytes[0] == 0x32 && bytes[1] == 0xff);
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 3, 2));
    answer = 64;
    assert(WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 62, 0xffffffffUL) == 2);
    assert(asked == 64 && bytes[0] == 0x6e && bytes[1] == 0x6f && bytes[2] == 0xee);
    answer = 65;
    assert(!WkXpReadBusPrefix(readNative, PCIConfiguration, 3, 5, bytes, 62, 2));
    cmos = TRUE;
    calls = 0;
    answer = 2;
    bytes[0] = bytes[1] = 0xee;
    assert(!WkXpReadBusPrefix(readNative, Cmos, 0, 5, bytes, 90, 2));
    assert(!calls && bytes[0] == 0xee && bytes[1] == 0xee);
    assert(WkXpReadBusPrefix(readNative, Cmos, 0, 5, bytes, 0, 2) == 2);
    assert(calls == 1 && asked == 2 && bytes[0] == 0x30 && bytes[1] == 0x31);
    testEisa();
    puts("wdxpbus_test: native PCI prefix, CMOS and EISA offsets, short transfers and refusals passed");
    return 0;
}
