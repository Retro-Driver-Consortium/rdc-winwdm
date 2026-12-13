/* The USB tap's native URB layouts.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WKN6SYS_USB_H
#define WKN6SYS_USB_H

#include <stddef.h>

/* See Windows 2000 DDK usbdi.h and WDK 7.1 inc/api/usb.h. The interface
 * and pipe arrays each have a count supplied by the originating USB client. */
typedef struct {
    USHORT Length, Function;
    LONG Status;
    PVOID DeviceHandle;
    ULONG Flags;
} SYS_URB_HEADER;                        /* usb.h _URB_HEADER */
typedef struct {
    SYS_URB_HEADER Hdr;
    PVOID PipeHandle;
    ULONG TransferFlags, TransferBufferLength;
    PVOID TransferBuffer;
    PMDL TransferBufferMdl;
} SYS_URB_TRANSFER;                      /* leading fields of _URB_BULK_OR_INTERRUPT_TRANSFER */

typedef struct {
    SYS_URB_TRANSFER Transfer;         /* Same prefix as _URB_CONTROL_DESCRIPTOR_REQUEST. */
    PVOID UrbLink;
    PVOID HcdEndpoint;
    PIRP HcdIrp;
    LIST_ENTRY HcdListEntry, HcdListEntry2;
    PVOID HcdCurrentIoFlushPointer, HcdExtension;
    USHORT Reserved1;
    UCHAR Index, DescriptorType;
    USHORT LanguageId, Reserved2;
} SYS_URB_DESCRIPTOR;
typedef struct {
    USHORT MaximumPacketSize;
    UCHAR EndpointAddress, Interval;
    ULONG PipeType;
    PVOID PipeHandle;
    ULONG MaximumTransferSize, PipeFlags;
} SYS_USB_PIPE;

typedef struct {
    USHORT Length;
    UCHAR InterfaceNumber, AlternateSetting, Class, SubClass, Protocol, Reserved;
    PVOID InterfaceHandle;
    ULONG NumberOfPipes;
    SYS_USB_PIPE Pipes[1];
} SYS_USB_INTERFACE;

typedef struct {
    SYS_URB_HEADER Hdr;
    PVOID ConfigurationDescriptor, ConfigurationHandle;
    SYS_USB_INTERFACE Interface;
} SYS_URB_CONFIG;

typedef struct {
    SYS_URB_HEADER Hdr;
    PVOID ConfigurationHandle;
    SYS_USB_INTERFACE Interface;
} SYS_URB_INTERFACE;

/* The functional host tests use their own DDK types. The compile-only
 * layout test supplies Windows-width types for each ABI. */
#ifndef WK6SYS_TEST
#ifdef _WIN64
C_ASSERT(sizeof(SYS_URB_HEADER) == 24);
C_ASSERT(offsetof(SYS_URB_TRANSFER, TransferBuffer) == 40);
C_ASSERT(sizeof(SYS_URB_TRANSFER) == 56);
C_ASSERT(offsetof(SYS_URB_DESCRIPTOR, DescriptorType) == 131);
C_ASSERT(sizeof(SYS_URB_DESCRIPTOR) == 136);
C_ASSERT(sizeof(SYS_USB_PIPE) == 24);
C_ASSERT(offsetof(SYS_USB_INTERFACE, Pipes) == 24);
C_ASSERT(sizeof(SYS_USB_INTERFACE) == 48);
C_ASSERT(offsetof(SYS_URB_CONFIG, Interface) == 40);
C_ASSERT(sizeof(SYS_URB_CONFIG) == 88);
C_ASSERT(offsetof(SYS_URB_INTERFACE, Interface) == 32);
C_ASSERT(sizeof(SYS_URB_INTERFACE) == 80);
#else
C_ASSERT(sizeof(SYS_URB_HEADER) == 16);
C_ASSERT(offsetof(SYS_URB_TRANSFER, TransferBuffer) == 28);
C_ASSERT(sizeof(SYS_URB_TRANSFER) == 36);
C_ASSERT(offsetof(SYS_URB_DESCRIPTOR, DescriptorType) == 75);
C_ASSERT(sizeof(SYS_URB_DESCRIPTOR) == 80);
C_ASSERT(sizeof(SYS_USB_PIPE) == 20);
C_ASSERT(offsetof(SYS_USB_INTERFACE, Pipes) == 16);
C_ASSERT(sizeof(SYS_USB_INTERFACE) == 36);
C_ASSERT(offsetof(SYS_URB_CONFIG, Interface) == 24);
C_ASSERT(sizeof(SYS_URB_CONFIG) == 60);
C_ASSERT(offsetof(SYS_URB_INTERFACE, Interface) == 20);
C_ASSERT(sizeof(SYS_URB_INTERFACE) == 56);
#endif
#endif

#endif /* WKN6SYS_USB_H */
