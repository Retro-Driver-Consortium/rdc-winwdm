/*
 * FxDsf.h - device simulation interface used by FxPkgFdo.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

/* TODO: Verify the simulator GUID, version and interface layout. */
#define RDC_KMDF_DSF_OFF 1
EXTERN_C const GUID GUID_WDF_DSF_INTERFACE;
EXTERN_C const USHORT WDM_DSF_INTERFACE_V1_0;

typedef struct _WDF_DSF_INTERFACE {
    INTERFACE Interface;
    PFN_IO_CONNECT_INTERRUPT_EX IoConnectInterruptEx;
    PFN_IO_DISCONNECT_INTERRUPT_EX IoDisconnectInterruptEx;
    PFN_IO_REPORT_INTERRUPT_ACTIVE IoReportInterruptActive;
    PFN_IO_REPORT_INTERRUPT_INACTIVE IoReportInterruptInactive;
} WDF_DSF_INTERFACE;
