/*
 * rdckmdftelemetry.c - the framework hooks for a build with telemetry off.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

struct _FX_DRIVER_GLOBALS;
struct FxDevice;

VOID NTAPI RegisterTelemetryProvider(VOID)
{
}

VOID NTAPI UnregisterTelemetryProvider(VOID)
{
}

VOID NTAPI LogDeviceStartTelemetryEvent(struct _FX_DRIVER_GLOBALS *globals,
                                        struct FxDevice *device)
{
    UNREFERENCED_PARAMETER(globals);
    UNREFERENCED_PARAMETER(device);
}
