/* A full resource descriptor's end. The includer has the DDK's layouts.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_RESLIST_H
#define WH_RESLIST_H

/* Device-specific data follows its descriptor, which the DDK allows only as
 * the last of its list; the next full descriptor comes after that data. */
static __inline PCM_FULL_RESOURCE_DESCRIPTOR WhAfterFull(PCM_FULL_RESOURCE_DESCRIPTOR full)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR d = full->PartialResourceList.PartialDescriptors + full->PartialResourceList.Count;
    ULONG data = 0;
    if (full->PartialResourceList.Count && d[-1].Type == CmResourceTypeDeviceSpecific)
        data = d[-1].u.DeviceSpecificData.DataSize;
    return (PCM_FULL_RESOURCE_DESCRIPTOR)((PUCHAR)d + data);
}

#endif
