/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_RDCKVER_H
#define WINWDM_RDCKVER_H

#define WK_KIT_STRINGIFY_INNER(value) #value
#define WK_KIT_STRINGIFY(value) WK_KIT_STRINGIFY_INNER(value)

#ifdef WK_KIT_VERSION
#define WK_KIT_CAPTION(name) name " " WK_KIT_STRINGIFY(WK_KIT_VERSION)
#else
#define WK_KIT_CAPTION(name) name
#endif

#endif
