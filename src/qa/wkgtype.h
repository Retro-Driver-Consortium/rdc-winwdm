/* WKGTYPE.SYS's one request (wkgaps_test.c), for it and WKGHAND.EXE: two
 * handles of the caller's process (design record 0185, section 2.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_WKGTYPE_H
#define WINWDM_QA_WKGTYPE_H
#define WKGTYPE_CHECK 0x00222004UL      /* CTL_CODE(FILE_DEVICE_UNKNOWN, 801h, METHOD_BUFFERED, FILE_ANY_ACCESS) */
typedef struct { HANDLE Event, Semaphore; } WKGTYPE_HANDLES;
#endif
