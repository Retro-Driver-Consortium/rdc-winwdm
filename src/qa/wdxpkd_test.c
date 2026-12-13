/* Debugger pair forwarding, including native lockout and status.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>
#include <ntddk.h>
#include "wdxpkd.h"

static unsigned enabled = 1, saved, calls;
static int depth;
static NTSTATUS policy = STATUS_SUCCESS;
static NTSTATUS NTAPI enable(VOID)
{
    ++calls;
    if (policy != STATUS_SUCCESS) return policy;
    if (--depth == 0) enabled = saved;
    return STATUS_SUCCESS;
}
static NTSTATUS NTAPI disable(VOID)
{
    ++calls;
    if (policy != STATUS_SUCCESS) return policy;
    if (!depth++) { saved = enabled; enabled = 0; }
    return STATUS_SUCCESS;
}

static unsigned lookups;
static PVOID lookup(PVOID owner, const char *name)
{
    ++lookups;
    if (owner != &lookups) return NULL;
    if (!strcmp(name, "KdEnableDebugger")) return (PVOID)enable;
    if (!strcmp(name, "KdDisableDebugger")) return (PVOID)disable;
    return NULL;
}

int main(void)
{
    WK_XP_KD_PAIR pair = {0}, enableOnly = {enable, NULL}, disableOnly = {NULL, disable};
    if (WkXpKdCall(&pair, 1) != STATUS_SUCCESS ||
        WkXpKdCall(&enableOnly, 1) != STATUS_SUCCESS ||
        WkXpKdCall(&disableOnly, 0) != STATUS_SUCCESS || calls) return 1;
    WkXpKdCapture(&pair, lookup, &lookups);
    if (lookups != 2) return 1;
    policy = STATUS_NOT_SUPPORTED;
    if (WkXpKdCall(&pair, 0) != policy || calls != 1 || depth || !enabled) return 1;
    policy = STATUS_SUCCESS;
    if (WkXpKdCall(&pair, 0) || WkXpKdCall(&pair, 0) ||
        depth != 2 || enabled) return 1;
    if (WkXpKdCall(&pair, 1) || depth != 1 || enabled) return 1;
    if (WkXpKdCall(&pair, 1) || depth || !enabled) return 1;
    if (WkXpKdCall(&pair, 1) || depth != -1 || !enabled || lookups != 2) return 1;
    puts("PASS: debugger pair capture, absence, lockout, nesting and unbalanced forwarding");
    return 0;
}
