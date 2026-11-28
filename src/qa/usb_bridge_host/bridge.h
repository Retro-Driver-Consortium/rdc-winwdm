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
typedef struct WH_NODE WH_NODE;
typedef struct {
    PVOID Usb;
    PDEVICE_OBJECT Self;
    WH_NODE *Node;
    WCHAR Link[32];
} WH_PDO;
typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    PWCHAR HardwareIds;
    WCHAR Service[64];
    BOOLEAN CanAdd;
} WH_DRIVER;
extern WH_DRIVER *WhDrivers;
ULONG WhWcsLen(PCWSTR string);
void WhLog(const char *format, ...);
void WhPnpLock(void);
void WhPnpUnlock(void);
void WhNodeDepart(WH_NODE *node);
#define WhIoDeleteDevice IoDeleteDevice
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev,
                       UCHAR cls, UCHAR sub, UCHAR proto, UCHAR speed, ULONG generation);
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link);
ULONG WhUsbList(PVOID buffer, ULONG capacity);
NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled);
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
#endif
