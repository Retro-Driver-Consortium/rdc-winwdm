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
#define STATUS_TIMEOUT ((NTSTATUS)0x00000102L)
#define STATUS_IO_DEVICE_ERROR ((NTSTATUS)0xC0000185L)
#define STATUS_DATA_ERROR ((NTSTATUS)0xC000003EL)
#define WhInterlockedFetchAdd(p, v) __atomic_fetch_add((p), (v), __ATOMIC_SEQ_CST)
#define WhInterlockedAdd(p, v) __atomic_add_fetch((p), (v), __ATOMIC_SEQ_CST)
#define WK_XCHG(p, v) __atomic_exchange_n((p), (v), __ATOMIC_ACQ_REL)
#define WH_MAX_PDOS 64
#define WH_TAG_PDO 0x4f44504bUL
#define FILE_DEVICE_BUS_EXTENDER 0x2a
#define FILE_DEVICE_CONTROLLER 4
#define PNPBus ((INTERFACE_TYPE)15)
#define WH_NODE_STARTED 1
#define WH_NODE_NODRIVER 6
#define WH_NODE_FAILED 5
typedef struct WH_NODE WH_NODE;
typedef struct WH_DRIVER {
    struct WH_DRIVER *Next;
    PWCHAR HardwareIds;
    WCHAR Service[64];
    BOOLEAN CanAdd;
} WH_DRIVER;
typedef struct {
    ULONG Tag, Index, Bus, Slot, Function;
    BOOLEAN Legacy, Started;
    INTERFACE_TYPE Interface;
    DEVICE_POWER_STATE Power;
    PCM_RESOURCE_LIST Raw, Translated;
    WH_DRIVER *Driver;
    ULONG UsbId;
    PVOID Usb;
    struct WH_USB_COMPOSITE_FUNCTION *UsbFunction;
    PDEVICE_OBJECT Self;
    WH_NODE *Node;
    WCHAR HardwareIds[256], CompatibleIds[128], InstanceId[16], Location[64], Name[32], Link[32];
} WH_PDO;
struct WH_NODE {
    ULONG Number, State;
    PDEVICE_OBJECT Pdo;
    WH_PDO *HostPdo;
    WH_NODE *Parent, *Child, *Sibling;
    WH_DRIVER *Function;
    WCHAR DeviceId[128], HardwareIds[512], CompatibleIds[256], InstanceId[64], Location[64], Description[64], KeyPath[160];
    BOOLEAN AttachmentKey;
};
typedef struct WH_USB_COMPOSITE_FUNCTION WH_USB_COMPOSITE_FUNCTION;
#define WhPdoIsUsb(pdo) ((pdo)->UsbId || (pdo)->UsbFunction)
NTSTATUS WhPnpCreateUsbPdo(WH_DRIVER *driver, ULONG extra, PDEVICE_OBJECT *out);
BOOLEAN WhUsbCompositeStart(WH_NODE *parent);
void WhUsbCompositeOnline(WH_PDO *pdo, BOOLEAN online);
void WhUsbCompositeRetire(WH_PDO *pdo);
NTSTATUS WhUsbCompositeDispatch(WH_PDO *pdo, PIRP irp);
NTSTATUS WhCallSync(PDEVICE_OBJECT target, PIRP irp);
#include "../../host/hdefer.h"
void WhDeferredRelease(ULONG resource);
typedef void (*WH_SYNC_FILL)(PVOID storage, PIO_STACK_LOCATION next, PVOID context);
typedef void (*WH_SYNC_CLAIM)(PVOID storage, PVOID context);
NTSTATUS WhCallOwned(PDEVICE_OBJECT target, PIRP irp, ULONG extra, WH_SYNC_FILL fill,
    WH_SYNC_CLAIM claim, PVOID context);

extern PDRIVER_OBJECT WhHostDriver, WhBusDriver;
extern WH_DRIVER *WhDrivers;
NTSTATUS IoGetDeviceObjectPointer(PUNICODE_STRING name, ACCESS_MASK access,
                                  PFILE_OBJECT *file, PDEVICE_OBJECT *device);
void WhUsbBridgeInit(void);
NTSTATUS WhUsbBridgeStart(void);
ULONG WhWcsLen(PCWSTR string);
ULONG multiBytes(PCWSTR multi);
void WhWcsCopy(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppend(PWCHAR to, PCWSTR from, SIZE_T capacity);
void WhWcsAppendHex(PWCHAR to, ULONG value, int digits, SIZE_T capacity);
void WhWcsAppendDec(PWCHAR to, ULONG value, SIZE_T capacity);
BOOLEAN WhDriverIsFunction(WH_DRIVER *driver, PCWSTR id);
void WhLog(const char *format, ...);
void WhPnpLock(void);
void WhPnpUnlock(void);
WH_NODE *WhNodeCreate(WH_NODE *parent, PDEVICE_OBJECT device, WH_PDO *pdo);
void WhNodeChooseDrivers(WH_NODE *node);
NTSTATUS WhNodeStart(WH_NODE *node, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated);
void WhNodeDepart(WH_NODE *node);
void WhPnpRun(void);
void WhAdoptDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT device);
void WhPnpSetStarted(WH_PDO *pdo, BOOLEAN started);
void WhPnpInitPciPdo(WH_PDO *pdo, PUCHAR config);
NTSTATUS IoCreateSymbolicLink(PUNICODE_STRING link, PUNICODE_STRING name);
VOID NTAPI WhIoDeleteDevice(PDEVICE_OBJECT device);
VOID NTAPI WhIoDetachDevice(PDEVICE_OBJECT device);
PDEVICE_OBJECT NTAPI WhIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
NTSTATUS WhPnpStartUsb(WH_DRIVER *driver, ULONG usbId, USHORT vid, USHORT pid, USHORT rev,
                       UCHAR cls, UCHAR sub, UCHAR proto, UCHAR speed, ULONG generation);
NTSTATUS IoDeleteSymbolicLink(PUNICODE_STRING link);
void WhUsbRefreshMatches(void);
ULONG WhUsbList(PVOID buffer, ULONG capacity);
NTSTATUS WhUsbQueryInterface(WH_PDO *pdo, PIO_STACK_LOCATION stack, NTSTATUS unhandled);
NTSTATUS WhUsbInternalControl(WH_PDO *pdo, PIRP irp);
NTSTATUS WhUsbHcDispatch(PIRP irp);
VOID NTAPI WhUsbRegisterHcFilter(PDEVICE_OBJECT device, PDEVICE_OBJECT filter);
PDEVICE_OBJECT NTAPI WhUsbHcAttach(PDEVICE_OBJECT source, PDEVICE_OBJECT target);
VOID NTAPI WhUsbHcDetach(PDEVICE_OBJECT target);
VOID NTAPI WhUsbHcDelete(PDEVICE_OBJECT device);
#ifdef WK_AVS_TEST
/* The AVStream fixture links the URB transport without the WINUSB bridge. */
static inline NTSTATUS WhUsbHcReference(PDEVICE_OBJECT *top) { *top = NULL; return STATUS_SUCCESS; }
static inline void WhUsbHcRelease(PDEVICE_OBJECT top) { (void)top; }
#else
NTSTATUS WhUsbHcReference(PDEVICE_OBJECT *top);
void WhUsbHcRelease(PDEVICE_OBJECT top);
#endif
#endif

/* These fixtures have no admission owner. */
#define WhWaitForSingleObject KeWaitForSingleObject
#define WhCallDriver IoCallDriver
#define WhHostOutsideBegin() FALSE
#define WhHostOutsideEnd(marked) ((void)(marked))
#define __try if (1)
#define __finally if (1)
