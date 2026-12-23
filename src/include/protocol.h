#ifndef WDM_KIT_PROTOCOL_H
#define WDM_KIT_PROTOCOL_H
/* Private VxD identifier for this development kit. */
#define WK_VXD_ID 0x7bd1
#define WK_SIGNATURE 0x574b
#define WK_DEVICE_TYPE 0x8337
#define WK_IOCTL ((0x8337UL << 16) | (0x800UL << 2))
#define WK_IOCTL_DEFERRED (WK_IOCTL + 4)
#define WK_IOCTL_STACK (WK_IOCTL + 12)
#define WK_IOCTL_PCI (WK_IOCTL + 16)
/* Internal-only stack depth diagnostic. */
#define WK_IOCTL_STACK_DEPTH (WK_IOCTL + 24)
/* VMM backend only: map, link and run a WDM .SYS image (kernel/vxd_loader.c). */
#define WK_IOCTL_LOAD (WK_IOCTL + 28)
/* FILE_WRITE_ACCESS. Uninstall detaches the kit's private filter before the
 * legacy I/O manager tests the device stack for outstanding attachments. */
#define WK_IOCTL_QUIESCE ((WK_IOCTL + 20) | (2UL << 14))
/* The hosted audio settings WINWDM.386 uses: a WK_AUDIO_POLICY (wkaudpol.h). */
#define WK_IOCTL_AUDIO_POLICY (WK_IOCTL + 32)
#define WK_IOCTL_TARGET_BASE (WK_IOCTL + 0x400UL)
#define WK_VXD_TARGET 0x5744
#define WK_VXD_PCI 0x5743
#define WK_VXD_AUDIO_VERSION 0x5750
#define WK_VXD_AUDIO_CAPS 0x5751
#define WK_VXD_AUDIO_FORMAT 0x5752
#define WK_VXD_AUDIO_OPEN 0x5753
#define WK_VXD_AUDIO_CLOSE 0x5754
#define WK_VXD_AUDIO_STATE 0x5755
#define WK_VXD_AUDIO_QUEUE 0x5756
#define WK_VXD_AUDIO_POLL 0x5757
#define WK_VXD_AUDIO_CANCEL 0x5758
#define WK_VXD_AUDIO_INIT 0x5759
#define WK_VXD_AUDIO_EXIT 0x575A
#define WK_VXD_AUDIO_RETIRE 0x575B
#define WK_VXD_AUDIO_PIN_INFO 0x575C
#define WK_VXD_AUDIO_SAVE_LEVELS 0x575D
#define WK_STACK_BASE 1
#define WK_STACK_FILTER 2
#endif
