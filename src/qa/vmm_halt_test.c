/* Host test of the Windows 95 platform halt over a fake master PIC and PIT.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "vxd_host.h"

static BOOLEAN started = TRUE, stopping;
static volatile ULONG tickTimeOut = 1;
static ULONG picMask, picInService, picReadCommand, picCommandWrites;
static ULONG pitReadCommand, pitStatus = 0x34; /* Loaded, low/high bytes, mode 2. */
static ULONG clockMs, haltCalls;
static unsigned failures, checks;

#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

ULONG WkPlatPortRead(USHORT port, ULONG width)
{
    CHECK(width == 1);
    switch (port) {
    case 0x21: return picMask;
    case 0x20:
        CHECK(picReadCommand == 0x0b);
        return picInService;
    case 0x40:
        CHECK(pitReadCommand == 0xe2);
        return pitStatus;
    default:
        CHECK(0);
        return 0;
    }
}

VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value)
{
    CHECK(width == 1);
    switch (port) {
    case 0x20:
        CHECK(value == 0x0b || value == 0x0a);
        picReadCommand = value;
        ++picCommandWrites;
        break;
    case 0x43:
        CHECK(value == 0xe2);
        pitReadCommand = value;
        break;
    default:
        CHECK(0);
    }
}

ULONG WkPlatMilliseconds(VOID) { return clockMs; }

static VOID WkPlatHaltMasked(VOID)
{
    CHECK(picReadCommand == 0x0a);
    ++haltCalls;
    ++clockMs;
}

#include "vmm_halt_test.inc"

#define WK_NO_HALT
#define WK_CM_TRACE
#define WkPlatHalt WkPlatHaltDisabled
#include "vmm_halt_test.inc"
#undef WkPlatHalt
#undef WK_CM_TRACE
#undef WK_NO_HALT

int main(void)
{
    BOOLEAN advanced = FALSE;

    CHECK(!WkPlatHaltDisabled(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    CHECK(!WkPlatHalt(0, &advanced));
    CHECK(picCommandWrites == 0);

    started = FALSE;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    started = TRUE;

    stopping = TRUE;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    stopping = FALSE;

    tickTimeOut = 0;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    tickTimeOut = 1;

    picMask = 1;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    picMask = 0;

    pitStatus = 0x74;                   /* Channel 0 count not loaded. */
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(picCommandWrites == 0);
    pitStatus = 0x34;

    picInService = 1;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(haltCalls == 0 && !advanced);
    CHECK(picCommandWrites == 2 && picReadCommand == 0x0a);

    picInService = 2;                   /* IRQ0 EOI, another IRQ in service. */
    picCommandWrites = 0;
    CHECK(WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(haltCalls == 1 && advanced);
    CHECK(picCommandWrites == 2 && picReadCommand == 0x0a);

    picInService = 3;                   /* IRQ0 in service again. */
    picCommandWrites = 0;
    advanced = FALSE;
    CHECK(!WkPlatHalt(WK_PLAT_INTERRUPT_FLAG, &advanced));
    CHECK(haltCalls == 1 && !advanced);
    CHECK(picCommandWrites == 2 && picReadCommand == 0x0a);

    if (failures) return 1;
    printf("PASS: %u platform halt checks\n", checks);
    return 0;
}
