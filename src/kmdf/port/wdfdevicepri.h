/*
 * wdfdevicepri.h - private device declarations used by the framework.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

typedef WDFIOTARGET (NTAPI *PFN_WDFDEVICEGETSELFIOTARGET)(
    PWDF_DRIVER_GLOBALS, WDFDEVICE);
typedef VOID (NTAPI *PFN_WDFDEVICEINITALLOWSELFIOTARGET)(
    PWDF_DRIVER_GLOBALS, PWDFDEVICE_INIT);
