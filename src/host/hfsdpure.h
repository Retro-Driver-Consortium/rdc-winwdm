/* Argument selection for the legacy NT FSD request builders.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HFSDPURE_H
#define WINWDM_HFSDPURE_H

static PLARGE_INTEGER WhFsdOffset(PLARGE_INTEGER offset, PLARGE_INTEGER zero)
{
    if (offset) return offset;
    zero->QuadPart = 0;
    return zero;
}

static ULONG WhFsdBuildMajor(ULONG major, PVOID *buffer, ULONG length)
{
    /* These requests have no data transfer, but legacy builders try to
     * allocate a buffer or MDL for them according to the device flags. */
    if (!length && (major == IRP_MJ_PNP || major == IRP_MJ_POWER)) {
        *buffer = NULL;
        return IRP_MJ_FLUSH_BUFFERS;
    }
    return major;
}

#endif
