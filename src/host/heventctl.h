/* WDMHOST's buffered common event control (record 0140).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WINWDM_HEVENTCTL_H
#define WINWDM_HEVENTCTL_H

#include "wk_evlog.h"

static NTSTATUS WhEventControl(void *buffer, ULONG in, ULONG out, int canWrite,
                               ULONG *written)
{
    const WK_EVLOG_REQUEST *request = (const WK_EVLOG_REQUEST *)buffer;

    *written = 0;
    if (!request || in != sizeof(*request)) return STATUS_INVALID_PARAMETER;
    if (request->Version != WK_EVLOG_VERSION) return STATUS_REVISION_MISMATCH;
    switch (request->Operation) {
    case WK_EVLOG_READ:
        if (request->Level || canWrite) return STATUS_INVALID_PARAMETER;
        *written = WkEvLogCopy(buffer, out);
        if (*written) return STATUS_SUCCESS;
        return out < WK_EVLOG_MAX_REPLY ? STATUS_BUFFER_TOO_SMALL : STATUS_DEVICE_BUSY;
    case WK_EVLOG_SET_LEVEL:
        if (out || request->Level < WK_EVLOG_ERROR || request->Level > WK_EVLOG_DEBUG)
            return STATUS_INVALID_PARAMETER;
        if (!canWrite) return STATUS_ACCESS_DENIED;
        return WkEvLogSetLevel(request->Level) ? STATUS_SUCCESS : STATUS_DEVICE_BUSY;
    default:
        return STATUS_INVALID_PARAMETER;
    }
}

#endif
