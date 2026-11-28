/* Internal control codes from the Windows 2000 DDK usbioctl.h.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define IOCTL_INTERNAL_USB_SUBMIT_URB 0x220003
#define IOCTL_INTERNAL_USB_RESET_PORT 0x220007
#define IOCTL_INTERNAL_USB_GET_PORT_STATUS 0x220013
#define IOCTL_INTERNAL_USB_CYCLE_PORT 0x22001f
#define USBD_PORT_ENABLED 1
#define USBD_PORT_CONNECTED 2

#define IOCTL_INTERNAL_USB_GET_BUS_INFO 0x220420
typedef enum { AcquireBusInfo = 5 } USB_NOTIFICATION_TYPE;
typedef struct {
    USB_NOTIFICATION_TYPE NotificationType;
    ULONG TotalBandwidth, ConsumedBandwidth, ControllerNameLength;
} USB_BUS_NOTIFICATION;
