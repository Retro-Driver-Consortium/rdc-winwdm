/* Force-include for the two-sink privacy model. Select the external
 * sink declarations while retaining the host behavior in the C modules.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_LOG_SINKS_H
#define WINWDM_QA_LOG_SINKS_H

#if defined(WK_VMM_LOG_HOST_TEST) && defined(WK_HOST_TEST)
#define WK_QA_LOG_PORT
#undef WK_HOST_TEST
#include "vxd_host.h"
#define WK_HOST_TEST
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022L)
#endif
#ifndef SYNCHRONIZE
#define SYNCHRONIZE 0x00100000L
#endif
typedef struct {
    ULONG HandleAttributes;
    ULONG GrantedAccess;
} OBJECT_HANDLE_INFORMATION, *POBJECT_HANDLE_INFORMATION;
#ifndef WK_CM_TRACE
/* Release host objects use WkCmTraceLog as their ring formatter. Its
 * companion port write is part of the host fallback, outside the gate. */
extern unsigned int WkQaRingOnly;
#define WkCmTracePort(...) ((void)0)
#define WkCmTracePair(port, ring, ...) do { \
    if (ring) { \
        ++WkQaRingOnly; \
        WkCmTraceLog(__VA_ARGS__); \
        --WkQaRingOnly; \
    } \
} while (0)
#define WkCmTraceRing(...) WkCmTracePair(0, 1, __VA_ARGS__)
#endif
#endif
#endif
