/* PROCESSOR_CACHE_TYPE as the WDK 7.1 and 8.1 headers declare it for every
 * target, forced into a compile of the portable 6.00 services so that a
 * definition of the system's names there fails make check as it fails the
 * WDK 7.1 build.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WDM600_KITCACHE_H
#define WINWDM_QA_WDM600_KITCACHE_H

typedef enum _PROCESSOR_CACHE_TYPE {
    CacheUnified,
    CacheInstruction,
    CacheData,
    CacheTrace
} PROCESSOR_CACHE_TYPE;

#endif
