/* Trace messages for the WKN6 loader and its embedded NDIS layer.
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKN6TRACE_H
#define WINWDM_WKN6TRACE_H

#ifdef WKN6_TRACE
#include "wkn6sys.h"

#if defined(WKN6_NDIS50) && !defined(WKN6_ROUTE_9X)
#define WK6_INIT_TRACE 1
#endif

#define WK6_TRACE_CALL(name) WkN6SysTrace("WKN6T: call " name "\n")
/* The Windows 2000 DDK declares InterlockedIncrement with PLONG. */
#define WK6_TRACE_FIRST(counter) \
    ((counter) < 8 && InterlockedIncrement((PLONG)&(counter)) <= 8)
#define WK6_TRACE_LIMITED_CALL(name) do { \
    static volatile LONG traceCalls; \
    if (WK6_TRACE_FIRST(traceCalls)) WK6_TRACE_CALL(name); \
} while (0)
#define WK6_TRACE_VALUE(label, value) do { \
    WkN6SysTraceValue("WKN6T: " label, (ULONG)(value)); \
    WkN6SysTrace("\n"); \
} while (0)
#define WK6_WIFI_TRACE(label, value) WK6_TRACE_VALUE("wifi face " label "=", value)
static __inline ULONG Wk6WifiTraceTick(void)
{
    ULONG tick = WkN6SysTraceTickMs();
    WK6_WIFI_TRACE("tick ms", tick);
    return tick;
}
#define WK6_WIFI_TRACE_TICK() Wk6WifiTraceTick()
#define WK6_TRACE_STATUS(label, value) WK6_TRACE_VALUE(label " status=", value)
#define WK6_TRACE_VENDOR(name) WkN6SysTrace("WKN6T: vendor " name "\n")
#define WK6_TRACE_STAGE(name) do { \
    static volatile LONG traceStage; \
    if (WK6_TRACE_FIRST(traceStage)) WkN6SysTrace("WKN6T: stage " name "\n"); \
} while (0)
#define WK6_TRACE_RETURN(label, value) do { \
    WKN6_STATUS traceStatus = (value); \
    WK6_TRACE_STATUS(label, traceStatus); \
    return traceStatus; \
} while (0)
#else
#define WK6_TRACE_CALL(name) ((void)0)
#define WK6_TRACE_LIMITED_CALL(name) ((void)0)
#define WK6_TRACE_VENDOR(name) ((void)0)
#define WK6_TRACE_STAGE(name) ((void)0)
#define WK6_TRACE_VALUE(label, value) ((void)0)
#define WK6_WIFI_TRACE(label, value) ((void)0)
#define WK6_WIFI_TRACE_TICK() ((void)0)
#define WK6_TRACE_STATUS(label, value) ((void)0)
#define WK6_TRACE_RETURN(label, value) return (value)
#endif

#ifdef WK6_INIT_TRACE
#define WK6_INIT_ENTER(name) WK6_TRACE_VALUE("call " name " status=", 0)
#define WK6_INIT_RESULT(name, status) do { \
    ULONG initStatus = (ULONG)(status); \
    if (initStatus == 0) WK6_TRACE_STATUS("ret " name, initStatus); \
    else WK6_TRACE_STATUS("non-success " name, initStatus); \
} while (0)
#define WK6_INIT_RETURN(name, value) do { \
    WKN6_STATUS result = (value); \
    WK6_INIT_RESULT(name, result); \
    return result; \
} while (0)
#else
#define WK6_INIT_ENTER(name) ((void)0)
#define WK6_INIT_RESULT(name, status) ((void)0)
#define WK6_INIT_RETURN(name, value) return (value)
#endif

#define WK6_TRACE_RET(name, value) WK6_TRACE_RETURN("ret " name, value)
#define WK6_TRACE_FAIL(name, tag, value) WK6_TRACE_STATUS("fail " name " " tag, value)
#define WK6_TRACE_FAIL_RET(name, tag, value) WK6_TRACE_RETURN("fail " name " " tag, value)

#endif
