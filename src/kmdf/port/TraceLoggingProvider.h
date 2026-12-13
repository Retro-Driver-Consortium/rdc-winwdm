/*
 * TraceLoggingProvider.h - TraceLogging telemetry is disabled in this build.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

#define g_TelemetryProvider 0
#define TRACELOGGING_DECLARE_PROVIDER(...)
#define TRACELOGGING_DEFINE_PROVIDER(...)
#define TraceLoggingProviderEnabled(...) FALSE
#define TraceLoggingRegister(...) STATUS_SUCCESS
#define TraceLoggingUnregister(...) ((void)0)
#define TraceLoggingWrite(...) ((void)0)
