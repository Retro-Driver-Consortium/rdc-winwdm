/*
 * rdckmdfdpc.c - FxDpc::Cancel's KeRemoveQueueDpc (rdckmdfdpc.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* WdfDpcCancel with Wait TRUE is documented for PASSIVE_LEVEL, the only level
 * the flush may be called at. A caller above it whose DPC is answered TRUE
 * gets the kernel's answer, with no flush, as Microsoft's file gives it (one
 * answered FALSE meets the framework's own flush, as before). After a TRUE the DPC was taken back or another
 * processor is about to run it; the flush returns once every DPC queued or
 * running at the call has finished (on Windows 2000, which does not export
 * the routine, the stubs' per-processor marker DPCs do the same). */
BOOLEAN NTAPI RdcKeRemoveQueueDpcWait(PRKDPC dpc, BOOLEAN wait)
{
    BOOLEAN queued = KeRemoveQueueDpc(dpc);
    if (queued && wait && KeGetCurrentIrql() == PASSIVE_LEVEL)
        KeFlushQueuedDpcs();
    return queued;
}
