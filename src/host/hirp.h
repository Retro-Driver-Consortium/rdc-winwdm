/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_NT3_IRP_H
#define WH_NT3_IRP_H

#define WH_NT3_IRP_LIMIT 256

PIRP NTAPI WhNt3AllocateIrp(CCHAR count, BOOLEAN quota);
PIRP NTAPI WhNt3MakeAssociatedIrp(PIRP master, CCHAR count);
VOID NTAPI WkIoInitializeAllocatedIrp(PIRP irp, USHORT size, CCHAR count);
VOID NTAPI WhNt3FreeIrp(PIRP irp);
NTSTATUS NTAPI WhNt3CallDriver(PDEVICE_OBJECT device, PIRP irp);
NTSTATUS FASTCALL WhNt3CallDriverFast(PDEVICE_OBJECT device, PIRP irp);
VOID NTAPI WhNt3CompleteRequest(PIRP irp, CCHAR boost);
VOID FASTCALL WhNt3CompleteRequestFast(PIRP irp, CCHAR boost);
/* Before the host wraps a slot's completion itself (its PoCallDriver), an
 * armed provenance wrapper there gives the routine it saved back. */
VOID WhNt3UnwrapSlot(PIRP irp, PIO_STACK_LOCATION slot);

#endif
