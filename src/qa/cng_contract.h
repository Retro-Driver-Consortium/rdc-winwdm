/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The BCrypt contract as one reading (design record 0116, section 6), shared
 * by the guest driver WKCNGT.SYS (cng_drv.c) and its host test
 * (cng_contract_test.c). Include <ntddk.h> and wkcng.h first.
 */
#ifndef WK_QA_CNG_CONTRACT_H
#define WK_QA_CNG_CONTRACT_H

/* The caller's: one line, without its line end, and the change to
 * DISPATCH_LEVEL and back around the calls that are made there. */
VOID CngSay(const char *line);
VOID CngRaise(VOID);
VOID CngLower(VOID);

/* Runs every check, saying "<name> ok" or "<name> FAILED <got> want <wanted>"
 * for each, "value <name> <hex>" for each reading that is not judged, and
 * last "<n> checks, <m> failed". Answers the number that failed. */
ULONG CngContract(VOID);

#endif
