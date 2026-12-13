/*
 * rdckmdfsec.c - secure creation of legacy device objects.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifdef RDC_KMDF_SECURITY_HOST_TEST
#include "kmdf_sec_host.h"
#else
#include <ntifs.h>
#include <wdmsec.h>
#endif

/*
 * Behaviour reference: WDK 7.1 wdmsec.lib (x86), as linked into Microsoft's
 * KMDF 1.9 Wdf01000.sys.
 */
static WCHAR SystemAndAdminSddl[] = L"D:P(A;;GA;;;SY)(A;;GA;;;BA)";
const UNICODE_STRING SDDL_DEVOBJ_SYS_ALL_ADM_ALL =
    RTL_CONSTANT_STRING(SystemAndAdminSddl);

#if defined(_M_IX86) || defined(__i386__)
C_ASSERT(FIELD_OFFSET(SE_EXPORTS, SeWorldSid) == 0xBC &&
         FIELD_OFFSET(SE_EXPORTS, SeNetworkSid) == 0xD4 &&
         FIELD_OFFSET(SE_EXPORTS, SeInteractiveSid) == 0xDC &&
         FIELD_OFFSET(SE_EXPORTS, SeLocalSystemSid) == 0xE0 &&
         FIELD_OFFSET(SE_EXPORTS, SeAliasAdminsSid) == 0xE4 &&
         FIELD_OFFSET(SE_EXPORTS, SeAliasUsersSid) == 0xE8 &&
         FIELD_OFFSET(SE_EXPORTS, SeAliasGuestsSid) == 0xEC);
#endif

#define WK_DEVICESEC_KMDF
#include "../../kernel/wkdevicesec.c"
