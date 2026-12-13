/* NT resource-map transaction for temporary detection claims.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HRESASSIGN_H
#define WINWDM_HRESASSIGN_H

#include <stddef.h>

static ULONG WhResCount(const UCHAR *p)
{
    ULONG result;
    UCHAR *out = (UCHAR *)&result;
    ULONG i;
    for (i = 0; i < sizeof(result); ++i) out[i] = p[i];
    return result;
}

/* XP DDK ntddk.h CM_RESOURCE_LIST. The native call has to walk the
 * variable-sized descriptors, so validate the complete list first. */
static BOOLEAN WhResValid(const CM_RESOURCE_LIST *list, ULONG bytes)
{
    const UCHAR *p = (const UCHAR *)list;
    const ULONG head = offsetof(CM_RESOURCE_LIST, List);
    const ULONG partials = offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors);
    const ULONG countField = offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.Count);
    const ULONG dataSize = offsetof(CM_PARTIAL_RESOURCE_DESCRIPTOR, u.DeviceSpecificData.DataSize);
    ULONG full, count, payload;

    if (!list || bytes < sizeof(ULONG)) return FALSE;
    full = WhResCount(p);
    if (!full) return TRUE;
    if (bytes < head || full > (bytes - head) / partials) return FALSE;
    p += head;
    bytes -= head;
    while (full--) {
        if (bytes < partials) return FALSE;
        count = WhResCount(p + countField);
        p += partials;
        bytes -= partials;
        if (count > bytes / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)) return FALSE;
        while (count--) {
            payload = 0;
            if (p[0] == CmResourceTypeDeviceSpecific) {
                if (count || full) return FALSE;
                payload = WhResCount(p + dataSize);
            }
            p += sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
            bytes -= sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR);
            if (payload > bytes) return FALSE;
            p += payload;
            bytes -= payload;
        }
    }
    return TRUE;
}

typedef NTSTATUS (*WH_RES_REPORT)(PVOID, PCM_RESOURCE_LIST, ULONG, PBOOLEAN);

static NTSTATUS WhResReport(WH_RES_REPORT report, PVOID owner, PCM_RESOURCE_LIST list,
    ULONG bytes, PBOOLEAN conflict)
{
    NTSTATUS status;
    *conflict = FALSE;
    status = report(owner, list, bytes, conflict);
    if (status == STATUS_CONFLICTING_ADDRESSES) *conflict = TRUE;
    return *conflict && NT_SUCCESS(status) ? STATUS_CONFLICTING_ADDRESSES : status;
}

#endif
