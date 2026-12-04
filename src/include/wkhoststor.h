/* Optional kernel interface for shared SCSI ports (design record 0056).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKHOSTSTOR_H
#define WINWDM_WKHOSTSTOR_H

/* IRP_MJ_INTERNAL_DEVICE_CONTROL on \Device\WdmHost. One PDEVICE_OBJECT (the shared
 * port) as input, one WK_HOST_STORAGE_UPDATE_V1 as output. Requires the NT DDK declarations. */
#define WK_IOCTL_HOST_STORAGE_UNIT_V1 0x00222438UL

typedef NTSTATUS (NTAPI *WK_HOST_STORAGE_UPDATE_V1)(PDEVICE_OBJECT function,
    PDEVICE_OBJECT port, UCHAR path, UCHAR target, UCHAR lun, BOOLEAN publish);

#endif
