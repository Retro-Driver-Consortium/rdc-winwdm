/* Native NT 4.0 product suite query.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HSUITE_H
#define WINWDM_HSUITE_H

static ULONG whSuiteMask;
static BOOLEAN whSuiteAvailable;

/* See design record 0097 for the SP3 kernel images and their suite byte. */
static ULONG WhNt4SuiteRva(ULONG stamp, ULONG checksum, ULONG imageSize)
{
    if (stamp == 0x337546bf && checksum == 0x000e92eb && imageSize == 0x000df500)
        return 0x0004b2d8;
    if (stamp == 0x337546ef && checksum == 0x000eabe4 && imageSize == 0x000e4080)
        return 0x0004ebe8;
    return 0;
}

static VOID WhNt4SuiteInit(BOOLEAN supportsSuites, const volatile ULONG *sharedMask,
                           const volatile unsigned char *sp3Mask)
{
    whSuiteMask = sharedMask ? *sharedMask : sp3Mask ? *sp3Mask : 0;
    whSuiteAvailable = sharedMask || sp3Mask || !supportsSuites;
}

static BOOLEAN NTAPI exVerifyNt4Suite(ULONG suite)
{
    return suite < 32 && (whSuiteMask & (1UL << suite)) != 0;
}

#endif
