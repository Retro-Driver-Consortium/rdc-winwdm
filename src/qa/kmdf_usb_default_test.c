/*
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>

typedef unsigned long ULONG;
#define USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE 0xffffffffUL

#define TransferSize NativeTransferSize
#include "kmdf_usb_default.h"
#undef TransferSize

static const ULONG NativeDefault = USBD_DEFAULT_MAXIMUM_TRANSFER_SIZE;

#include "rdckmdfusb.h"
#define TransferSize PeldrTransferSize
#include "kmdf_usb_default.h"
#undef TransferSize

int main(void)
{
    if (NativeTransferSize() != NativeDefault) {
        fprintf(stderr, "Normal KMDF default changed to %lu\n", NativeTransferSize());
        return 1;
    }
    if (PeldrTransferSize() != 16384UL) {
        fprintf(stderr, "PELDR requested %lu bytes per USB pipe, expected 16384\n",
                PeldrTransferSize());
        return 1;
    }
    puts("KMDF USB defaults passed for both image types");
    return 0;
}
