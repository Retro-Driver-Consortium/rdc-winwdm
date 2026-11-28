/* Kernel adapter for the NT USB PDO transport fixture.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_QA_USB_BRIDGE_H
#define WK_QA_USB_BRIDGE_H
#include <ntddk.h>
#define WhAlloc ExAllocatePool
#define WhFree(p) do { if (p) ExFreePool(p); } while (0)
#define WhCopy RtlCopyMemory
#define WhZero RtlZeroMemory
#define MmGetSystemAddressForMdl(mdl) ((mdl)->StartVa ? (PUCHAR)(mdl)->StartVa + (mdl)->ByteOffset : NULL)
#define STATUS_DEVICE_NOT_CONNECTED ((NTSTATUS)0xC000009DL)
#define STATUS_DATA_ERROR ((NTSTATUS)0xC000003EL)
#define WK_ADD_FETCH(p, v) __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
typedef struct { PVOID Usb; } WH_PDO;
NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled);
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
#endif
