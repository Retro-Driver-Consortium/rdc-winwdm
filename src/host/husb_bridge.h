/* WINUSB client interface and hosted USB PDO state.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_USB_BRIDGE_H
#define WH_USB_BRIDGE_H

/* Interface layouts from WINUSB's winusbcli.h, versions 3 and 4, and design record 0026, section 7 for v5. */
#define UC_CALL __cdecl
typedef struct {
    ULONG Id;
    USHORT Vid, Pid, BcdDevice;
    UCHAR Class, SubClass, Protocol, Speed, NumInterfaces, Pad;
    char Manufacturer[32];
    char Product[48];
} UC_DEVINFO;
typedef struct {
    void *Context;
    void (UC_CALL *Arrival)(void *context, const UC_DEVINFO *info);
    void (UC_CALL *Removal)(void *context, ULONG id);
} UC_CLIENT;
typedef struct UC_XFER_ {
    ULONG Id;
    UCHAR Endpoint, Pad[3];
    void *Buf;
    ULONG Len, Actual;
    int Status;
    void (UC_CALL *Complete)(struct UC_XFER_ *x);
    void *Context, *Private;
} UC_XFER;
typedef struct UC_ISO_PACKET_ { ULONG Offset, Length, Actual; int Status; } UC_ISO_PACKET;
typedef struct {
    ULONG Registration, Attachment;
    UCHAR FirstInterface, Reserved[3];
} UC_FUNCTION_TOKEN;
typedef struct {
    UCHAR FirstInterface, InterfaceCount, Class, SubClass, Protocol;
    UCHAR Reserved[3];
} UC_FUNCTION_ID;
typedef struct {
    UC_FUNCTION_TOKEN Token;
    UC_DEVINFO Device;
    UC_FUNCTION_ID Iad;
} UC_FUNCTION_INFO;
typedef struct {
    ULONG Size;
    void *Context;
    int (UC_CALL *Interest)(void *context, const UC_DEVINFO *dev, const UC_FUNCTION_ID *video);
    void (UC_CALL *Arrival)(void *context, const UC_FUNCTION_INFO *info);
    void (UC_CALL *Removal)(void *context, const UC_FUNCTION_TOKEN *token);
} UC_FUNCTION_CLIENT;
typedef struct { UCHAR Interface, Alternate; } UC_FUNCTION_ALT;
typedef struct {
    UCHAR RequestType, Request;
    USHORT Value, Index, Length;
} UC_FUNCTION_SETUP;
typedef struct {
    ULONG Flags, RequestedFrame, PacketCount;
    UC_ISO_PACKET *Packets;
    ULONG ResultFlags, ActualFrame;
} UC_FUNCTION_ISO;
typedef struct {
    ULONG TotalBitsPerSecond, ConsumedBitsPerSecond, NameBytes;
} UC_FUNCTION_BUS;
typedef struct { ULONG Code; UCHAR Endpoint, Reserved[3]; } UC_FUNCTION_OPERATION;

typedef struct {
    ULONG Version, Size;
    int (UC_CALL *Register)(const UC_CLIENT *client);
    void (UC_CALL *Unregister)(const UC_CLIENT *client);
    int (UC_CALL *GetInfo)(ULONG id, UC_DEVINFO *info);
    int (UC_CALL *GetDescriptor)(ULONG id, UCHAR type, UCHAR index, void *buffer, ULONG length, ULONG *actual);
    int (UC_CALL *Control)(ULONG id, UCHAR requestType, UCHAR request, USHORT value, USHORT index, void *buffer,
                           USHORT length, ULONG timeoutMs, ULONG *actual);
    int (UC_CALL *Transfer)(ULONG id, UCHAR endpoint, void *buffer, ULONG length, ULONG timeoutMs, ULONG *actual);
    int (UC_CALL *Claim)(ULONG id, int claim);
    int (UC_CALL *Submit)(UC_XFER *x);           /* version 3 */
    void (UC_CALL *Cancel)(UC_XFER *x);
    int (UC_CALL *Abort)(ULONG id, UCHAR endpoint);
    int (UC_CALL *SubmitIso)(UC_XFER *x, struct UC_ISO_PACKET_ *packets, ULONG count);   /* version 4 */
    int (UC_CALL *RegisterFunctions)(ULONG action, const UC_FUNCTION_CLIENT *client);
    int (UC_CALL *GetFunctionDescriptor)(const UC_FUNCTION_TOKEN *token, UCHAR type, UCHAR index,
                                         USHORT language, void *buffer, ULONG length, ULONG *actual);
    int (UC_CALL *SelectFunctionInterfaces)(const UC_FUNCTION_TOKEN *token, ULONG mode,
                                            const UC_FUNCTION_ALT *pairs, ULONG count);
    int (UC_CALL *FunctionControl)(const UC_FUNCTION_TOKEN *token, const UC_FUNCTION_SETUP *setup,
                                   void *buffer, ULONG bufBytes, ULONG timeoutMs, ULONG *actual);
    int (UC_CALL *SubmitFunction)(const UC_FUNCTION_TOKEN *token, UC_XFER *x, UC_FUNCTION_ISO *iso);
    int (UC_CALL *QueryFunctionFrame)(const UC_FUNCTION_TOKEN *token, ULONG *frame);
    int (UC_CALL *QueryFunctionBus)(const UC_FUNCTION_TOKEN *token, ULONG includeName, void *buf,
                                    ULONG capacity, ULONG *required);
    int (UC_CALL *FunctionOperation)(const UC_FUNCTION_TOKEN *token, const UC_FUNCTION_OPERATION *op,
                                     ULONG *portStatus);
} WINUSB_DEV_IF;

typedef struct {
    ULONG Kind, Number;
    void *Self;
    ULONG Magic;
    const WINUSB_DEV_IF *If;
} WINUSB_DEV_EXT;
#define WINUSB_DEV_EXT_MAGIC 0x56444E55UL

#if defined(_MSC_VER)
#define UC_SIZE(type, bytes) typedef char type##_abi_size[sizeof(type) == (bytes) ? 1 : -1]
#define UC_OFFSET(type, field, offset) \
    typedef char type##_##field##_abi_offset[FIELD_OFFSET(type, field) == (offset) ? 1 : -1]
UC_SIZE(UC_DEVINFO, 96);
UC_SIZE(UC_CLIENT, 12);
UC_SIZE(UC_XFER, 36);
UC_SIZE(UC_ISO_PACKET, 16);
UC_SIZE(UC_FUNCTION_TOKEN, 12);
UC_SIZE(UC_FUNCTION_ID, 8);
UC_SIZE(UC_FUNCTION_INFO, 116);
UC_SIZE(UC_FUNCTION_CLIENT, 20);
UC_SIZE(UC_FUNCTION_ALT, 2);
UC_SIZE(UC_FUNCTION_SETUP, 8);
UC_SIZE(UC_FUNCTION_ISO, 24);
UC_SIZE(UC_FUNCTION_BUS, 12);
UC_SIZE(UC_FUNCTION_OPERATION, 8);
UC_SIZE(WINUSB_DEV_IF, 84);
UC_OFFSET(WINUSB_DEV_IF, SubmitIso, 48);
UC_OFFSET(WINUSB_DEV_IF, RegisterFunctions, 52);
UC_OFFSET(WINUSB_DEV_IF, GetFunctionDescriptor, 56);
UC_OFFSET(WINUSB_DEV_IF, SelectFunctionInterfaces, 60);
UC_OFFSET(WINUSB_DEV_IF, FunctionControl, 64);
UC_OFFSET(WINUSB_DEV_IF, SubmitFunction, 68);
UC_OFFSET(WINUSB_DEV_IF, QueryFunctionFrame, 72);
UC_OFFSET(WINUSB_DEV_IF, QueryFunctionBus, 76);
UC_OFFSET(WINUSB_DEV_IF, FunctionOperation, 80);
#undef UC_OFFSET
#undef UC_SIZE
#endif

#define UC_CONFIG_MAX 4096
#define UC_BUS_NAME_MAX 128
#define UC_FUNCTION_INTERFACES 2
#define UC_FUNCTION_REGISTER 1
#define UC_FUNCTION_UNREGISTER 2
#define UC_SELECT_ALL 1
#define UC_SELECT_ONE 2
#define UC_DESELECT 3
#define UC_ISO_ASAP 1
#define UC_ISO_FRAME_VALID 1
#define UC_OP_ABORT 1
#define UC_OP_RESET_PIPE 2
#define UC_OP_CLEAR_STALL 3
#define UC_OP_RESET_CLEAR 4
#define UC_OP_PORT_STATUS 5
#define UC_OP_PORT_RESET 6
#define UC_OP_PORT_CYCLE 7
#define UC_PORT_CONNECTED 1
#define UC_PORT_ENABLED 2
#define UC_SPEED_HIGH 2
#define UC_ISO_MAX 256
#define UC_XFER_MAX 0x40000
#define UC_ERR_NODEV (-5)
#define UC_ERR_NOMEM (-6)
#define UC_ERR_PARAM (-7)
#define UC_ERR_IO (-8)
#define UC_ERR_BUSY (-9)
#define UC_ERR_CANCELLED (-10)
#define UC_ERR_ACCESS (-11)
#define UC_ERR_SHORT_BUFFER (-12)
#define UC_ERR_BAD_FRAME (-13)
#define UC_ERR_LATE (-14)
#define UC_ERR_NOT_SUPPORTED (-15)
#define UC_ERR_TIMEOUT (-16)
#define UC_ERR_STALL (-17)
/* An active Windows pipe handle names one selection of an endpoint. */
typedef struct {
    ULONG Token;
    ULONG NextIsoFrame;
    USHORT MaximumPacket;
    UCHAR Interface, Type, Interval;
    BOOLEAN Submitted, IsoSubmitting;
} WH_USB_PIPE;

typedef struct {
    ULONG Id;
    volatile BOOLEAN Gone;
    UCHAR Speed;
    UC_FUNCTION_TOKEN Function;
    UCHAR InterfaceCount, Alternate[UC_FUNCTION_INTERFACES], ConfigurationValue;
    KEVENT Control;
    KSPIN_LOCK PipeLock;
    WH_USB_PIPE Pipes[32];
    BOOLEAN ChangingPipes;
    ULONG Submitting;
    KEVENT SubmissionsIdle;
    PVOID Config;      /* the selected configuration (a copy) */
    WH_PDO *Pdo;
    WORK_QUEUE_ITEM RetireWork;
} WH_USBDEV;
/* A zero registration denotes a legacy whole-device PDO. */
BOOLEAN WhUsbAcquire(WH_USBDEV *usb, BOOLEAN function);
void WhUsbRelease(BOOLEAN function);
void WhUsbTransferStart(BOOLEAN function);
void WhUsbTransferDone(BOOLEAN function);
void WhUsbBridgeStop(BOOLEAN functionsOnly);
void WhUsbInitFunction(WH_USBDEV *usb, const UC_FUNCTION_INFO *function);
void WhUsbBuildIds(const UC_DEVINFO *dev, const UC_FUNCTION_ID *iad,
                   PWCHAR hardware, PWCHAR compatible);
NTSTATUS WhPnpStartUsbFunction(const UC_FUNCTION_INFO *info);
BOOLEAN WhUsbPublish(WH_PDO *pdo, ULONG generation);
void WhUsbRetire(WH_PDO *pdo);
extern const WINUSB_DEV_IF *WhUsbInterface;
extern BOOLEAN WhUsbIso;

#endif
