/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define CTL_CODE(type, function, method, access) \
    ((unsigned long)(type) << 16 | (unsigned long)(access) << 14 | (unsigned long)(function) << 2 | (method))
