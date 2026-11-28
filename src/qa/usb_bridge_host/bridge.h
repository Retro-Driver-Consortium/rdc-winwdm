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
#define MmGetMdlByteCount(mdl) ((mdl)->ByteCount)
#define MDL_SOURCE_IS_NONPAGED_POOL 4
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xC0000022L)
#define STATUS_BUFFER_TOO_SMALL ((NTSTATUS)0xC0000023L)
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xC00000B5L)
#define STATUS_IO_DEVICE_ERROR ((NTSTATUS)0xC0000185L)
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
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity);
BOOLEAN WhDriverIsFunction(WH_DRIVER *driver, PCWSTR id);
void WhLog(const char *format, ...);
void WhPnpLock(void);
void WhPnpUnlock(void);
void WhNodeDepart(WH_NODE *node);
#define WhIoDeleteDevice IoDeleteDevice
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev,
                       UCHAR cls, UCHAR sub, UCHAR proto, UCHAR speed, ULONG generation);
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link);
void WhUsbRefreshMatches(void);
ULONG WhUsbList(PVOID buffer, ULONG capacity);
NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled);
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
#endif
