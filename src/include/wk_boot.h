/*
 * The driver host at the system's start (design record 0035): the protocol
 * between WDMHOST.SYS and a boot provider, a kernel driver that holds whole
 * image files in memory for the life of the system, for a start at which no
 * file can be opened (a boot start, or text-mode Setup before the driver
 * disk's values are written). Both requests are internal device controls,
 * so no program reaches them; both are sent at PASSIVE_LEVEL.
 *
 * WK_BOOT_IOCTL_IMAGE, to the provider's device WK_BOOT_PROVIDER_NAME,
 * METHOD_NEITHER, Type3InputBuffer a WK_BOOT_IMAGE: in, Name, the file's
 * base name in ASCII, any case, with its terminator; out, Base and Size,
 * the file's bytes, which stay where they are while the system runs.
 * STATUS_SUCCESS, or STATUS_OBJECT_NAME_NOT_FOUND where the provider holds
 * no file of that name.
 *
 * WK_BOOT_IOCTL_HOST, to the host's device \Device\WdmHost, no buffers:
 * every driver under the host's Drivers key that is not loaded is loaded
 * and its devices started, then the host waits as at its start (its values
 * BootQuietMs and BootWaitMs, or BootDiskWaitMs for a USB boot volume).
 * IoStatus.Information: the number loaded.
 *
 * No kernel call and no C library here: the declarations only, which a
 * provider of another repository restates.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WK_BOOT_H
#define WINWDM_WK_BOOT_H

#define WK_BOOT_PROVIDER_NAME L"\\Device\\WdmHostImages"

/* CTL_CODE(FILE_DEVICE_UNKNOWN, 0x90A, METHOD_NEITHER, FILE_ANY_ACCESS)
 * and the same with function 0x90B and METHOD_BUFFERED, written out so
 * that this header needs no system header. */
#define WK_BOOT_IOCTL_IMAGE 0x0022242BUL
#define WK_BOOT_IOCTL_HOST  0x0022242CUL

#define WK_BOOT_NAME_CHARS 32u

typedef struct WK_BOOT_IMAGE {
    char Name[WK_BOOT_NAME_CHARS];     /* in: the base name, terminated */
    void *Base;                        /* out */
    unsigned long Size;                /* out */
} WK_BOOT_IMAGE;

#endif
