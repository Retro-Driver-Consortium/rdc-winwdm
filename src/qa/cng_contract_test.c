/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The host test of the guest reading cng_contract.c: the same checks over
 * src/kernel/wkcng.c on the build host, so that a guest's answer that differs
 * comes from the guest. The calls made at DISPATCH_LEVEL there take no
 * memory; this test refuses any it would take between CngRaise and CngLower.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ntddk.h>
#include "../kernel/wkcng.h"
#include "../kernel/wkcngalg.h"
#include "cng_contract.h"
#include "cng_expect.h"

static int held, raised, wrong;

PVOID WkCngTestAllocate(ULONG bytes)
{
    if (raised) { ++wrong; printf("FAIL memory taken at DISPATCH_LEVEL\n"); }
    ++held;
    return malloc(bytes);
}

VOID WkCngTestFree(PVOID block) { --held; free(block); }
VOID CngRaise(VOID) { raised = 1; }
VOID CngLower(VOID) { raised = 0; }
VOID CngSay(const char *line) { puts(line); wrong += cngValueWrong(line); }

int main(void)
{
    ULONG failed = CngContract();
    wrong += cngValuesMissing() + cngLengthsWrong();
    if (held) { ++wrong; printf("FAIL %d blocks still held\n", held); }
    printf("cng_contract_test: %u checks failed, %d other failures\n", (unsigned)failed, wrong);
    return failed || wrong;
}
