/*++

Copyright (c) Microsoft Corporation

Module Name:

    FxPerfTrace.hpp

Abstract:

    This is header file for perf trace methods.

Author:



Environment:

    Kernel mode only

Revision History:

Notes:

--*/

/* Changes: Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#if defined(RDC_KMDF_TRACE_OFF)
#define FxPerfTraceDpc(...) ((void)0)
#define FxPerfTraceInterrupt(...) ((void)0)
#define FxPerfTracePassiveInterrupt(...) ((void)0)
#define FxPerfTraceWorkItem(...) ((void)0)
#else

//
// Version starts from 2 to be in sync with ETW versioning
//
#define WDF_DPC_EVENT_VERSION_2         2
#define WDF_INTERRUPT_EVENT_VERSION_2   2
#define WDF_WORK_ITEM_EVENT_VERSION_2   2

FORCEINLINE
VOID
FxPerfTraceDpc(
    _In_ PVOID DriverCallback
    )
{
    PWMI_WDF_NOTIFY_ROUTINE perfTraceCallback = NULL;

    //
    // Trace driver's ISR using perf trace callback. If the perf trace callback
    // is NULL, it means either perf tracing is not enabled, or this OS 
    // doesn't support perf tracing for WDF (note only win8+ supports WDF perf
    // trace callbacks). 
    //
    perfTraceCallback = FxLibraryGlobals.PerfTraceRoutines->DpcNotifyRoutine;
    if (perfTraceCallback != NULL) {
        (perfTraceCallback) (DriverCallback,            // event data
                             sizeof(PVOID),             // sizeof event 
                             PERF_WDF_DPC,              // group mask
                             PERFINFO_LOG_TYPE_WDF_DPC, // hook id
                             WDF_DPC_EVENT_VERSION_2    // version
                             );
    }
}

FORCEINLINE
VOID
FxPerfTraceInterrupt(
    _In_ PVOID DriverCallback
    )
{
    PWMI_WDF_NOTIFY_ROUTINE perfTraceCallback = NULL;

    perfTraceCallback = FxLibraryGlobals.PerfTraceRoutines->InterruptNotifyRoutine;
    if (perfTraceCallback != NULL) {
        (perfTraceCallback) (DriverCallback,           // event data
                             sizeof(PVOID),            // sizeof event 
                             PERF_WDF_INTERRUPT,       // group mask
                             PERFINFO_LOG_TYPE_WDF_INTERRUPT, // hook id
                             WDF_INTERRUPT_EVENT_VERSION_2    // version
                             );
    }
}

FORCEINLINE
VOID
FxPerfTracePassiveInterrupt(
    _In_ PVOID DriverCallback
    )
{
    PWMI_WDF_NOTIFY_ROUTINE perfTraceCallback = NULL;

    perfTraceCallback = FxLibraryGlobals.PerfTraceRoutines->InterruptNotifyRoutine;
    if (perfTraceCallback != NULL) {
        (perfTraceCallback) (DriverCallback,          
                             sizeof(PVOID),           
                             PERF_WDF_INTERRUPT,      
                             PERFINFO_LOG_TYPE_WDF_PASSIVE_INTERRUPT, 
                             WDF_INTERRUPT_EVENT_VERSION_2
                             );
    }
}

FORCEINLINE
VOID
FxPerfTraceWorkItem(
    _In_ PVOID DriverCallback
    )
{
    PWMI_WDF_NOTIFY_ROUTINE perfTraceCallback = NULL;

    perfTraceCallback = FxLibraryGlobals.PerfTraceRoutines->WorkItemNotifyRoutine;
    if (perfTraceCallback != NULL) {
        (perfTraceCallback) (DriverCallback,          
                             sizeof(PVOID),           
                             PERF_WORKER_THREAD,      
                             PERFINFO_LOG_TYPE_WDF_WORK_ITEM, 
                             WDF_WORK_ITEM_EVENT_VERSION_2
                             );
    }
}


#endif
