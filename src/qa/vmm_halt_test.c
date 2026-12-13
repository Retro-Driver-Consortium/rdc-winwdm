/* Host test of the Windows 95 platform halt over a fake master PIC and PIT.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "vxd_vmm.h"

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

static BOOLEAN dmaMasked, ownsChannel, loseDuringClaim;
static ULONG claims, releases, queries, claimMasks, discardMasks;
static USHORT availableChannels;

ULONG WkPlatDisable(VOID)
{
    ULONG token = dmaMasked;
    dmaMasked = TRUE;
    return token;
}
VOID WkPlatRestore(ULONG token) { dmaMasked = (BOOLEAN)token; }
ULONG WkPlat31VmmVersion(VOID) { return 0x0400; }
int WkVxdLoaded(const char *name) { return name[0] == 'V'; }
ULONG WK_CDECL WkVdmadVersion(VOID) { return 0x0400; }
WK_CONFIGRET WK_CDECL WkCmLocateDevNode(WK_DEVNODE *node, const char *id, unsigned long flags)
{
    CHECK(!dmaMasked && !id && !flags);
    *node = 1;
    return WK_CR_SUCCESS;
}
WK_CONFIGRET WK_CDECL WkCmQueryFreeDma(PVOID data, ULONG length, WK_DEVNODE root, ULONG type, ULONG flags)
{
    CHECK(!dmaMasked && length == sizeof(USHORT) && root == 1 && type == 3 && !flags);
    ++queries;
    *(USHORT *)data = availableChannels;
    return WK_CR_SUCCESS;
}
BOOLEAN WkPnpOwnsDmaChannel(PDEVICE_OBJECT pdo, ULONG channel)
{
    CHECK(dmaMasked && pdo && channel == 2);
    return ownsChannel;
}
ULONG WK_CDECL WkVdmadClaim(ULONG channel)
{
    CHECK(!dmaMasked && channel == 2);
    ++claims;
    if (loseDuringClaim) {
        ownsChannel = FALSE;
        availableChannels = 0;
    }
    return 42;
}
VOID WK_CDECL WkVdmadRelease(ULONG handle)
{
    CHECK(!dmaMasked && handle == 42);
    CHECK(!loseDuringClaim || discardMasks == releases);
    ++releases;
}
ULONG WK_CDECL WkVdmadCount(ULONG handle, ULONG mask)
{
    CHECK(handle == 42 && mask == 1);
    if (dmaMasked) ++discardMasks;
    else ++claimMasks;
    return 0;
}

#include "vmm_platform_dma_test.inc"

static void testDmaClaim(void)
{
    DEVICE_OBJECT device;
    ownsChannel = TRUE;
    availableChannels = 1U << 2;
    CHECK(WkPlatDmaClaim(NULL, 2) == 42 && queries == 2 && claims == 1);
    WkPlatDmaRelease(42);
    loseDuringClaim = TRUE;
    CHECK(!WkPlatDmaClaim(&device, 2) && releases == 2);
    CHECK(!WkPlatDmaClaim(&device, 2) && claims == 2);
    availableChannels = 1U << 2;
    CHECK(!WkPlatDmaClaim(NULL, 2) && queries == 4 && releases == 3);
    CHECK(!WkPlatDmaClaim(NULL, 2) && claims == 3 && queries == 5);
    CHECK(claimMasks == 3 && discardMasks == 2 && !dmaMasked);
}

int main(void)
{
    BOOLEAN advanced = FALSE;

    testDmaClaim();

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
