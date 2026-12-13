/*
 * rdckmdfdpc.h - FxDpc::Cancel's KeRemoveQueueDpc, made to keep its Wait.
 *
 * On the NT 5 kernels (Windows 2000, XP, Server 2003) KeRemoveQueueDpc answers
 * TRUE when the DPC was queued at its first, unlocked look, also when another
 * processor has just taken it off the queue and is about to run it (the
 * ReactOS copy, ntoskrnl/ke/dpc.c, has the same shape). Microsoft's
 * FxDpc::Cancel (kmdf/src/core/fxdpc.cpp, kept as it arrived) takes TRUE as
 * proof that the callback will not run and flushes only on FALSE, so
 * WdfDpcCancel(Wait=TRUE) could return while the callback runs and its client
 * free the callback's context. build_kmdf.py defines RDC_KMDF_DPC_CANCEL for
 * fxdpc.cpp alone, whose one call of KeRemoveQueueDpc is in FxDpc::Cancel with
 * its parameter Wait in scope; the call then also flushes after a TRUE when
 * Wait is set. A Wait=FALSE cancel answers at once, as Microsoft's file does.
 * The macro holds for the whole of fxdpc.cpp; the rule in src/Makefile that
 * builds src/qa/kmdf_dpc_cancel_test.c checks that fxdpc.cpp names
 * KeRemoveQueueDpc on one line only, and the test builds FxDpc::Cancel's own
 * body over this header.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RDCKMDFDPC_H
#define RDCKMDFDPC_H

#ifdef __cplusplus
extern "C" {
#endif
BOOLEAN NTAPI RdcKeRemoveQueueDpcWait(PRKDPC dpc, BOOLEAN wait);
#ifdef __cplusplus
}
#endif

#ifdef RDC_KMDF_DPC_CANCEL
#define KeRemoveQueueDpc(dpc) RdcKeRemoveQueueDpcWait((dpc), Wait)
#endif

#endif
