/*
 * wdfiotargetpri.h - private I/O target declarations used by the framework.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

typedef NTSTATUS (NTAPI *PFN_WDFIOTARGETSELFASSIGNDEFAULTIOQUEUE)(
    PWDF_DRIVER_GLOBALS, WDFIOTARGET, WDFQUEUE);
