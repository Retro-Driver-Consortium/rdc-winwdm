/*
 * device_common.h - capabilities collected by the kernel PnP stack.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

typedef struct _STACK_DEVICE_CAPABILITIES {
    DEVICE_CAPABILITIES DeviceCaps;
    DEVICE_WAKE_DEPTH DeepestWakeableDstate[PowerSystemHibernate + 1];
} STACK_DEVICE_CAPABILITIES, *PSTACK_DEVICE_CAPABILITIES;
