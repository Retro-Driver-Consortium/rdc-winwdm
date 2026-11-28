/* WINUSB client interface and hosted USB PDO state.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_USB_BRIDGE_H
#define WH_USB_BRIDGE_H

/* Interface layouts from WINUSB's winusbcli.h, versions 3 and 4. */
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
} WINUSB_DEV_IF;
#define UC_SPEED_HIGH 2
#define UC_ISO_MAX 256
#define UC_XFER_MAX 0x40000
#define UC_ERR_NODEV (-5)
#define UC_ERR_BUSY (-9)
#define UC_ERR_CANCELLED (-10)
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
    KMUTEX Control;
    KSPIN_LOCK PipeLock;
    WH_USB_PIPE Pipes[32];
    PVOID Config;      /* the selected configuration (a copy) */
    WH_PDO *Pdo;
    WORK_QUEUE_ITEM RetireWork;
} WH_USBDEV;
BOOLEAN WhUsbPublish(WH_PDO *pdo, ULONG generation);
void WhUsbRetire(WH_PDO *pdo);
extern const WINUSB_DEV_IF *WhUsbInterface;
extern BOOLEAN WhUsbIso;

#endif
