/*
 * The capability word of a device in the hosts' device lists (design record
 * 0034, section 3.1): the driver host's tree on NT 3.1 to 4.0 (the caps:
 * field of WH_IOCTL_TREE's lines) and the gateway's nodes on Windows 95
 * (WK_GATE_NODE.Flags, src/include/wk_gate.h). The word is the configuration
 * manager's, the CM_DEVCAP_ bits of the Windows 2000 DDK's cfgmgr32.h, which
 * that header gives for CM_DRP_CAPABILITIES; each bit is set from the
 * DEVICE_CAPABILITIES field of the same name. DeviceD1, DeviceD2, the
 * WakeFrom fields and WarmEjectSupported have no bit there and are not
 * carried. Plain C, no kernel call: the macro takes a pointer to any
 * structure with the ten fields, so the host, the VMM backend and the host
 * tests share it (qa/hpure_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKDEVCAP_H
#define WINWDM_WKDEVCAP_H

#define WK_DEVCAP_LOCKSUPPORTED     0x00000001UL
#define WK_DEVCAP_EJECTSUPPORTED    0x00000002UL
#define WK_DEVCAP_REMOVABLE         0x00000004UL
#define WK_DEVCAP_DOCKDEVICE        0x00000008UL
#define WK_DEVCAP_UNIQUEID          0x00000010UL
#define WK_DEVCAP_SILENTINSTALL     0x00000020UL
#define WK_DEVCAP_RAWDEVICEOK       0x00000040UL
#define WK_DEVCAP_SURPRISEREMOVALOK 0x00000080UL
#define WK_DEVCAP_HARDWAREDISABLED  0x00000100UL
#define WK_DEVCAP_NONDYNAMIC        0x00000200UL
#define WK_DEVCAP_ALL               0x000003FFUL

#define WK_DEVCAP_WORD(c) \
    (((c)->LockSupported ? WK_DEVCAP_LOCKSUPPORTED : 0UL) | \
     ((c)->EjectSupported ? WK_DEVCAP_EJECTSUPPORTED : 0UL) | \
     ((c)->Removable ? WK_DEVCAP_REMOVABLE : 0UL) | \
     ((c)->DockDevice ? WK_DEVCAP_DOCKDEVICE : 0UL) | \
     ((c)->UniqueID ? WK_DEVCAP_UNIQUEID : 0UL) | \
     ((c)->SilentInstall ? WK_DEVCAP_SILENTINSTALL : 0UL) | \
     ((c)->RawDeviceOK ? WK_DEVCAP_RAWDEVICEOK : 0UL) | \
     ((c)->SurpriseRemovalOK ? WK_DEVCAP_SURPRISEREMOVALOK : 0UL) | \
     ((c)->HardwareDisabled ? WK_DEVCAP_HARDWAREDISABLED : 0UL) | \
     ((c)->NonDynamic ? WK_DEVCAP_NONDYNAMIC : 0UL))

#endif
