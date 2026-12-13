/*
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef RDCKMDFUSB_H
#define RDCKMDFUSB_H

#ifndef USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE
#include <usb.h>
#endif

/* Select requests built by KMDF feed this limit to native OHCI's descriptor
 * reservation. Keep the reservation finite without excluding the 8,200-byte
 * firmware write (design record 0101, section 8).
 */
#undef USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE
#define USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE (16UL * 1024UL)

#endif
