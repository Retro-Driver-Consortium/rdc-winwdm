/* The one usbdlib.h type src/kernel/usbd_legacy.c takes, for its host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_QA_USBD_USBDLIB_H
#define WK_QA_USBD_USBDLIB_H

typedef struct {
    PUSB_INTERFACE_DESCRIPTOR InterfaceDescriptor;
    PUSBD_INTERFACE_INFORMATION Interface;
} USBD_INTERFACE_LIST_ENTRY, *PUSBD_INTERFACE_LIST_ENTRY;

#endif
