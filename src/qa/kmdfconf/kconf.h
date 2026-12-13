/*
 * kconf.h: shared by the KMDF conformance client (RDCKC9.SYS, RDCKC11.SYS)
 * and its guest tool (KCONFD.EXE).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KCONF_H
#define KCONF_H

#define KC_HWID        "ROOT\\RDCKCONF"
#define KC_DEVNAME     L"\\Device\\RdcKConf"
#define KC_LINKNAME    L"\\DosDevices\\RdcKConf"
#define KC_CTLNAME     L"\\Device\\RdcKConfCtl"
#define KC_CTLLINK     L"\\DosDevices\\RdcKConfCtl"
#define KC_USERPATH    "\\\\.\\RdcKConf"
#define KC_CTLPATH     "\\\\.\\RdcKConfCtl"

#define KC_CODE(n)     (((0x22UL) << 16) | (0UL << 14) | ((0x800UL + (n)) << 2) | 0UL)

/* groups run by the guest tool, in order; each answers STATUS_SUCCESS when it ran */
#define KC_IOCTL_TIMER     KC_CODE(1)
#define KC_IOCTL_WORK      KC_CODE(2)
#define KC_IOCTL_DPC       KC_CODE(3)
#define KC_IOCTL_REQUEST   KC_CODE(4)
#define KC_IOCTL_PEND      KC_CODE(5)   /* park the request in the manual queue */
#define KC_IOCTL_TAKE      KC_CODE(6)   /* retrieve the parked request and complete it */
#define KC_IOCTL_QUEUE     KC_CODE(7)
#define KC_IOCTL_TARGET    KC_CODE(8)
#define KC_IOCTL_IDLE      KC_CODE(9)
#define KC_IOCTL_ARM       KC_CODE(10)  /* the unload preparation: timer, work item, DPC running */
#define KC_IOCTL_CTLPING   KC_CODE(11)  /* control device */
#define KC_IOCTL_FILEOBJ   KC_CODE(12)
#define KC_IOCTL_STATE     KC_CODE(13)  /* queue counts, to show what is pending */

#define KC_IOCTL_CHECK     KC_CODE(14)  /* check for skipped probes in this load */

#endif
