/* Guest probe for the KS object rules, linked into the WKKSK1 build of
 * the synthetic AVStream source (qa/avstream_mini.c with WK_KS_K1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef AVSTREAM_K1_H
#define AVSTREAM_K1_H

/* Each check writes one line through DbgPrint, which the driver host keeps
 * in its log (HOSTCTL log):
 *   WKKSK1: <check>: status=<8 hex digits> value=<decimal> PASS|FAIL
 * qa/avstream_k1_read.py names every check a reading must show. */
NTSTATUS NTAPI WkK1PostStart(PKSDEVICE device);
NTSTATUS NTAPI WkK1Start(PKSDEVICE device, PIRP irp, PCM_RESOURCE_LIST translated, PCM_RESOURCE_LIST raw);
extern const KSFILTER_DESCRIPTOR *WkK1FilterDescriptor;
VOID WkK1PinCreate(PKSPIN pin);
VOID WkK1PinClose(PKSPIN pin);
/* Returns TRUE with the status the process dispatch is to return when a
 * scripted pass of the processing checks answers instead of the source. */
BOOLEAN WkK1Process(PKSPIN pin, NTSTATUS *status);
NTSTATUS NTAPI WkK1QueryStop(PKSDEVICE device, PIRP irp);
NTSTATUS NTAPI WkK1QueryRemove(PKSDEVICE device, PIRP irp);
VOID NTAPI WkK1Remove(PKSDEVICE device, PIRP irp);

#endif
